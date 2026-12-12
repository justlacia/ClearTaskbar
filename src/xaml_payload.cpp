// SPDX-License-Identifier: MIT
// Narrow XAML diagnostics client. This code does not hook or patch Explorer.
#include "xaml_bridge.hpp"
#include "xaml_reconnect.hpp"
#include <shobjidl.h>
#include <xamlom.h>
#ifdef GetCurrentTime
#undef GetCurrentTime
#endif
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Shapes.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace {
using namespace cleartaskbar;
namespace wx = winrt::Windows::UI::Xaml;
namespace wf = winrt::Windows::Foundation;
namespace wc = winrt::Windows::UI::Core;

void Close(HANDLE& value) noexcept { if (value) CloseHandle(value); value = nullptr; }
struct Channel {
    HANDLE mapping{}, changed{}, ready{}, restored{}, owner{};
    XamlSharedState* state{};
    ~Channel() {
        if (state) UnmapViewOfFile(state);
        Close(mapping); Close(changed); Close(ready); Close(restored); Close(owner);
    }
    bool Enabled() const noexcept { return state->enabled && !state->stopping; }
    void Notify() noexcept {
        DWORD pid = 0;
        const auto hwnd = reinterpret_cast<HWND>(state->ownerWindow);
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == state->ownerPid && !state->stopping)
            PostMessageW(hwnd, kXamlStatusMessage, 0, 0);
    }
    void Error(HRESULT hr) noexcept {
        InterlockedExchange(&state->lastError, hr);
        Notify();
    }
    static std::shared_ptr<Channel> Open(const std::wstring& base) {
        if (base.size() > 100 || base.rfind(L"Local\\ClearTaskbar.Xaml.{", 0) != 0)
            winrt::throw_hresult(E_INVALIDARG);
        auto channel = std::make_shared<Channel>();
        channel->mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, (base + L".map").c_str());
        winrt::check_bool(channel->mapping != nullptr);
        channel->state = static_cast<XamlSharedState*>(MapViewOfFile(channel->mapping,
            FILE_MAP_ALL_ACCESS, 0, 0, sizeof(XamlSharedState)));
        winrt::check_bool(channel->state != nullptr);
        auto* state = channel->state;
        if (state->magic != kXamlMagic || state->version != 1 ||
            state->targetPid != GetCurrentProcessId()) winrt::throw_hresult(E_INVALIDARG);
        channel->changed = OpenEventW(SYNCHRONIZE, FALSE, (base + L".changed").c_str());
        channel->ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, (base + L".ready").c_str());
        channel->restored = OpenEventW(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, (base + L".restored").c_str());
        DWORD pid{};
        GetWindowThreadProcessId(reinterpret_cast<HWND>(state->ownerWindow), &pid);
        if (!pid || pid != state->ownerPid) winrt::throw_hresult(E_INVALIDARG);
        channel->owner = OpenProcess(SYNCHRONIZE, FALSE, state->ownerPid);
        winrt::check_bool(channel->changed && channel->ready && channel->restored && channel->owner);
        return channel;
    }
};

// Each record is touched only on the UI thread on which its element lives.
struct Record : std::enable_shared_from_this<Record> {
    winrt::weak_ref<wx::FrameworkElement> element;
    wf::IInspectable savedLocal{nullptr};
    std::shared_ptr<Channel> channel;
    int64_t token{};
    bool changed{}, inWrite{}, registered{};

    static bool Restorable(const wf::IInspectable& value) {
        if (!value || value == wx::DependencyProperty::UnsetValue()) return true;
        return static_cast<bool>(value.try_as<wf::IReference<wx::Visibility>>());
    }
    bool Apply(bool enabled) noexcept {
        try {
            auto target = element.get();
            if (!target) {
                if (changed) { changed = false; InterlockedDecrement(&channel->state->appliedCount); }
                return true;
            }
            auto property = wx::UIElement::VisibilityProperty();
            if (enabled && !changed) {
                savedLocal = target.ReadLocalValue(property);
                // Never overwrite an expression/binding that cannot be restored.
                if (!Restorable(savedLocal)) return true;
            }
            if (enabled) {
                inWrite = true;
                target.Visibility(wx::Visibility::Collapsed);
                inWrite = false;
                if (!changed) {
                    changed = true;
                    InterlockedIncrement(&channel->state->appliedCount);
                }
            } else if (!enabled && changed) {
                inWrite = true;
                if (!savedLocal || savedLocal == wx::DependencyProperty::UnsetValue())
                    target.ClearValue(property);
                else target.SetValue(property, savedLocal);
                inWrite = false;
                changed = false;
                savedLocal = nullptr;
                InterlockedDecrement(&channel->state->appliedCount);
            }
            return true;
        } catch (...) {
            inWrite = false;
            channel->Error(winrt::to_hresult());
            return false;
        }
    }
    void Register(const wx::FrameworkElement& target) {
        const std::weak_ptr<Record> weak = shared_from_this();
        token = target.RegisterPropertyChangedCallback(wx::UIElement::VisibilityProperty(),
            [weak](auto const& sender, auto const& property) noexcept {
                if (auto self = weak.lock(); self && !self->inWrite && self->changed) {
                    try {
                        // Preserve a newer shell/theme value rather than restoring
                        // a stale snapshot after a theme change.
                        auto value = sender.ReadLocalValue(property);
                        if (!Restorable(value)) {
                            // A new binding/expression belongs to Explorer. Giving
                            // it up is safer than replacing an unrestorable value.
                            self->changed = false;
                            self->savedLocal = nullptr;
                            InterlockedDecrement(&self->channel->state->appliedCount);
                            self->channel->Error(HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED));
                            return;
                        }
                        // An effective-value notification can leave our local override intact.
                        const auto local = value.try_as<wf::IReference<wx::Visibility>>();
                        if (local && local.Value() == wx::Visibility::Collapsed) return;
                        self->savedLocal = value;
                        self->Apply(self->channel->Enabled());
                    } catch (...) { self->channel->Error(winrt::to_hresult()); }
                }
            });
        registered = true;
    }
    bool Cleanup() noexcept {
        bool success = Apply(false);
        try {
            if (registered) {
                if (auto target = element.get())
                    target.UnregisterPropertyChangedCallback(wx::UIElement::VisibilityProperty(), token);
                registered = false;
            }
        } catch (...) { channel->Error(winrt::to_hresult()); success = false; }
        return success;
    }
};

struct ThreadContext {
    wc::CoreDispatcher dispatcher{nullptr};
    std::unordered_map<InstanceHandle, std::shared_ptr<Record>> records;
    // records are only accessed on dispatcher; only the outer context map is locked.
    bool Apply(bool enabled, bool cleanup) noexcept {
        bool success = true;
        try {
            // A property write can synchronously trigger another tree notification.
            // Never retain a live map iterator across calls into Explorer.
            const auto snapshot = records;
            for (const auto& [handle, record] : snapshot) {
                auto current = records.find(handle);
                if (current == records.end() || current->second != record) continue;
                if (cleanup) {
                    records.erase(current);
                    success = record->Cleanup() && success;
                } else {
                    success = record->Apply(enabled) && success;
                    if (!record->element.get()) {
                        current = records.find(handle);
                        if (current != records.end() && current->second == record) records.erase(current);
                    }
                }
            }
        } catch (...) { success = false; }
        return success;
    }
};

struct RestoreBatch {
    std::atomic<unsigned> remaining{1};
    std::shared_ptr<Channel> channel;
    std::atomic<bool> acknowledge{false};
    void Done() noexcept {
        if (remaining.fetch_sub(1) == 1) {
            if (acknowledge) SetEvent(channel->restored);
            channel->Notify();
        }
    }
};

bool IsTaskbarBackground(const wx::FrameworkElement& element) {
    if (!element.try_as<wx::Shapes::Rectangle>()) return false;
    const auto name = element.Name();
    if (name != L"BackgroundFill" && name != L"BackgroundStroke") return false;
    wx::DependencyObject ancestor = element;
    for (unsigned depth = 0; depth < 32 && ancestor; ++depth) {
        if (winrt::get_class_name(ancestor) == L"Taskbar.TaskbarFrame") return true;
        ancestor = wx::Media::VisualTreeHelper::GetParent(ancestor);
    }
    return false;
}

struct Watcher : winrt::implements<Watcher, IVisualTreeServiceCallback2> {
    winrt::com_ptr<IXamlDiagnostics> diagnostics;
    winrt::com_ptr<IVisualTreeService> service;
    std::shared_ptr<Channel> channel;
    std::mutex mutex;
    std::unordered_map<DWORD, std::shared_ptr<ThreadContext>> contexts;
    std::atomic<bool> finishing{false};

    Watcher(winrt::com_ptr<IXamlDiagnostics> value, std::shared_ptr<Channel> ipc)
        : diagnostics(std::move(value)), service(diagnostics.as<IVisualTreeService>()),
          channel(std::move(ipc)) {}

    HRESULT STDMETHODCALLTYPE OnVisualTreeChange(ParentChildRelation,
            VisualElement visual, VisualMutationType mutation) noexcept override {
        if (mutation == Remove) {
            // No strings other than Handle are valid for Remove notifications.
            try {
                std::shared_ptr<ThreadContext> context;
                { std::lock_guard lock(mutex);
                  const auto it = contexts.find(GetCurrentThreadId());
                  if (it != contexts.end()) context = it->second; }
                if (context) {
                    const auto it = context->records.find(visual.Handle);
                    if (it != context->records.end()) {
                        auto record = it->second;
                        context->records.erase(it);
                        if (context->records.empty()) {
                            std::lock_guard lock(mutex);
                            contexts.erase(GetCurrentThreadId());
                        }
                        record->Cleanup();
                        if (channel->Enabled() && !channel->state->appliedCount) {
                            InterlockedCompareExchange(&channel->state->lastError,
                                HRESULT_FROM_WIN32(ERROR_NOT_FOUND), S_OK);
                        }
                        channel->Notify();
                    }
                }
            } catch (...) { channel->Error(winrt::to_hresult()); }
            return S_OK;
        }
        // XAML diagnostics transfers these BSTRs to the callback.
        struct Strings {
            VisualElement value;
            ~Strings() { SysFreeString(value.Type); SysFreeString(value.Name);
                SysFreeString(value.SrcInfo.FileName); SysFreeString(value.SrcInfo.Hash); }
        } strings{visual};
        try {
            if (finishing || channel->state->stopping || !visual.Name ||
                (wcscmp(visual.Name, L"BackgroundFill") != 0 &&
                 wcscmp(visual.Name, L"BackgroundStroke") != 0)) return S_OK;
            wf::IInspectable object{nullptr};
            winrt::check_hresult(diagnostics->GetIInspectableFromHandle(visual.Handle,
                reinterpret_cast<::IInspectable**>(winrt::put_abi(object))));
            const auto element = object.try_as<wx::FrameworkElement>();
            if (!element || !IsTaskbarBackground(element)) return S_OK;
            std::shared_ptr<ThreadContext> context;
            {
                std::lock_guard lock(mutex);
                auto& slot = contexts[GetCurrentThreadId()];
                if (!slot) { slot = std::make_shared<ThreadContext>(); slot->dispatcher = element.Dispatcher(); }
                context = slot;
            }
            if (context->records.contains(visual.Handle)) return S_OK;
            auto record = std::make_shared<Record>();
            record->element = winrt::make_weak(element);
            record->channel = channel;
            record->Register(element);
            context->records.emplace(visual.Handle, record);
            if (record->Apply(channel->Enabled()) && record->changed) channel->Error(S_OK);
        } catch (...) { channel->Error(winrt::to_hresult()); }
        return S_OK; // A malformed/changed shell tree must never fault Explorer.
    }
    HRESULT STDMETHODCALLTYPE OnElementStateChanged(InstanceHandle, VisualElementState,
                                                    LPCWSTR) noexcept override { return S_OK; }

    void Dispatch(bool cleanup) noexcept {
        try {
            std::vector<std::shared_ptr<ThreadContext>> copy;
            { std::lock_guard lock(mutex);
              for (auto const& [id, context] : contexts) { (void)id; copy.push_back(context); } }
            auto batch = std::make_shared<RestoreBatch>();
            batch->channel = channel;
            batch->acknowledge = cleanup;
            for (auto const& context : copy) {
                batch->remaining.fetch_add(1);
                try {
                    auto ipc = channel;
                    context->dispatcher.RunAsync(wc::CoreDispatcherPriority::Normal,
                        [context, batch, ipc, cleanup]() noexcept {
                            if (!context->Apply(ipc->Enabled(), cleanup)) batch->acknowledge = false;
                            batch->Done();
                        });
                } catch (...) {
                    channel->Error(winrt::to_hresult());
                    // Do not acknowledge complete restoration if a live UI thread
                    // rejected dispatch. Host exits after its bounded wait.
                    batch->acknowledge = false;
                    batch->Done();
                }
            }
            batch->Done();
        } catch (...) { channel->Error(winrt::to_hresult()); }
    }

    static DWORD WINAPI Run(void* raw) noexcept {
        std::unique_ptr<winrt::com_ptr<Watcher>> holder(static_cast<winrt::com_ptr<Watcher>*>(raw));
        auto self = std::move(*holder);
        holder.reset();
        const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        // The idle listener has no Watcher object holding a C++/WinRT module reference.
        struct ListenerLifetime {
            ListenerLifetime() { ++winrt::get_module_lock(); }
            ~ListenerLifetime() { --winrt::get_module_lock(); }
        } lifetime;
        XamlReconnect listener;
        bool listening = false;
        while (self) {
            auto ipc = self->channel;
            const HRESULT hr = self->service->AdviseVisualTreeChange(self.get());
            if (FAILED(hr)) {
                ipc->Error(hr);
                SetEvent(ipc->ready);
                SetEvent(ipc->restored);
                break;
            }
            InterlockedCompareExchange(&ipc->state->lastError,
                HRESULT_FROM_WIN32(ERROR_NOT_FOUND), E_PENDING);
            ipc->Notify();
            SetEvent(ipc->ready);
            HANDLE events[]{ipc->owner, ipc->changed};
            while (!ipc->state->stopping) {
                const DWORD wait = WaitForMultipleObjects(2, events, FALSE, INFINITE);
                if (wait != WAIT_OBJECT_0 + 1) break;
                if (!ipc->state->stopping) self->Dispatch(false);
            }

            self->finishing = true;
            InterlockedExchange(&ipc->state->enabled, 0);
            InterlockedExchange(&ipc->state->stopping, 1);
            const HRESULT detached = self->service->UnadviseVisualTreeChange(self.get());
            // Do not keep an endpoint that never exposed taskbar backgrounds.
            if (!listening && SUCCEEDED(detached) && ipc->state->lastError == S_OK) {
                try { listening = listener.Listen(); }
                catch (...) { listening = false; }
            }
            self->Dispatch(true);
            if (!listening || FAILED(detached) ||
                WaitForSingleObject(ipc->restored, 3000) != WAIT_OBJECT_0) break;

            // Drop all callbacks, UI references and old process handles before
            // sleeping. The next controller gets a fresh watcher and snapshot.
            auto diagnostics = self->diagnostics;
            self = nullptr;
            ipc.reset();
            GUID id{};
            while (listener.Wait(id)) {
                try {
                    wchar_t guid[40]{};
                    if (!StringFromGUID2(id, guid, 40)) continue;
                    auto next = Channel::Open(L"Local\\ClearTaskbar.Xaml." + std::wstring(guid));
                    if (next->state->stopping || WaitForSingleObject(next->owner, 0) != WAIT_TIMEOUT)
                        continue;
                    self = winrt::make_self<Watcher>(diagnostics, std::move(next));
                    break;
                } catch (...) {
                    // The requester may have exited while restoration completed.
                }
            }
        }
        self = nullptr;
        if (SUCCEEDED(apartment)) CoUninitialize();
        return 0;
    }
    void Start() {
        auto argument = std::make_unique<winrt::com_ptr<Watcher>>(get_strong());
        HANDLE thread = CreateThread(nullptr, 0, Run, argument.get(), 0, nullptr);
        winrt::check_bool(thread != nullptr);
        argument.release();
        CloseHandle(thread); // Thread retains a strong reference through completion.
    }
};

struct Site : winrt::implements<Site, IObjectWithSite> {
    winrt::com_ptr<IUnknown> site;
    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* value) noexcept override {
        try {
            site.copy_from(value);
            if (!value) return S_OK;
            auto diagnostics = site.as<IXamlDiagnostics>();
            BSTR data = nullptr;
            winrt::check_hresult(diagnostics->GetInitializationData(&data));
            std::wstring base;
            try { if (data) base.assign(data, SysStringLen(data)); }
            catch (...) { SysFreeString(data); throw; }
            SysFreeString(data);
            auto watcher = winrt::make_self<Watcher>(std::move(diagnostics), Channel::Open(base));
            watcher->Start();
            return S_OK;
        } catch (...) { return winrt::to_hresult(); }
    }
    HRESULT STDMETHODCALLTYPE GetSite(REFIID iid, void** out) noexcept override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return site ? site->QueryInterface(iid, out) : E_FAIL;
    }
};

struct Factory : winrt::implements<Factory, IClassFactory> {
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID iid, void** out) noexcept override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        try { return winrt::make_self<Site>()->QueryInterface(iid, out); }
        catch (...) { return winrt::to_hresult(); }
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) noexcept override { return S_OK; }
};
}

extern "C" HRESULT __stdcall DllGetClassObject(REFCLSID clsid, REFIID iid, void** out) {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (clsid != cleartaskbar::kXamlPayloadClsid) return CLASS_E_CLASSNOTAVAILABLE;
    try { return winrt::make_self<Factory>()->QueryInterface(iid, out); }
    catch (...) { return winrt::to_hresult(); }
}
extern "C" HRESULT __stdcall DllCanUnloadNow() {
    return winrt::get_module_lock() ? S_FALSE : S_OK;
}
