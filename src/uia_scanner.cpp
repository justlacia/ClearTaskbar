// SPDX-License-Identifier: MIT
#include "uia_scanner.hpp"
#include <objbase.h>
#include <UIAutomation.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cwchar>
#include <iterator>
#include <mutex>
#include <thread>
#include <utility>

namespace cleartaskbar {
namespace {
using Microsoft::WRL::ComPtr;

struct NotifyState {
    std::atomic<HWND> window{};
    UINT dirtyMessage{};
    std::atomic_bool dirtyPosted{};
    void Dirty() noexcept {
        const HWND target = window.load();
        if (target && !dirtyPosted.exchange(true)) {
            if (!PostMessageW(target, dirtyMessage, 0, 0)) dirtyPosted = false;
        }
    }
};

// UIA can deliver a late event after Remove... returns. COM ownership and this
// small shared state keep callbacks independent of the scanner object's life.
class ChangeHandler final : public IUIAutomationStructureChangedEventHandler,
                            public IUIAutomationPropertyChangedEventHandler {
public:
    explicit ChangeHandler(std::shared_ptr<NotifyState> notify) : notify_(std::move(notify)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IUIAutomationStructureChangedEventHandler))
            *object = static_cast<IUIAutomationStructureChangedEventHandler*>(this);
        else if (iid == __uuidof(IUIAutomationPropertyChangedEventHandler))
            *object = static_cast<IUIAutomationPropertyChangedEventHandler*>(this);
        if (!*object) return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto count = --references_;
        if (!count) delete this;
        return count;
    }
    HRESULT STDMETHODCALLTYPE HandleStructureChangedEvent(IUIAutomationElement*, StructureChangeType, SAFEARRAY*) override {
        notify_->Dirty();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE HandlePropertyChangedEvent(IUIAutomationElement*, PROPERTYID, VARIANT) override {
        notify_->Dirty();
        return S_OK;
    }
private:
    std::atomic<ULONG> references_{1};
    std::shared_ptr<NotifyState> notify_;
};

struct Subscription {
    HWND hwnd{};
    DWORD pid{};
    ComPtr<IUIAutomationElement> root;
    bool structure{};
    bool properties{};
};

bool IsTaskbar(HWND hwnd) {
    wchar_t name[96]{};
    return GetClassNameW(hwnd, name, static_cast<int>(std::size(name))) &&
        (!std::wcscmp(name, L"Shell_TrayWnd") || !std::wcscmp(name, L"Shell_SecondaryTrayWnd"));
}

std::wstring HresultMessage(const wchar_t* operation, HRESULT hr) {
    wchar_t suffix[32]{};
    swprintf_s(suffix, L" (0x%08lX)", static_cast<unsigned long>(hr));
    return std::wstring(operation) + suffix;
}

bool CachedBool(IUIAutomationElement* element, PROPERTYID property, bool& value) {
    VARIANT result;
    VariantInit(&result);
    const HRESULT hr = element->GetCachedPropertyValue(property, &result);
    const bool ok = SUCCEEDED(hr) && result.vt == VT_BOOL;
    value = ok && result.boolVal != VARIANT_FALSE;
    VariantClear(&result);
    return ok;
}

std::wstring CachedText(IUIAutomationElement* element, PROPERTYID property) {
    VARIANT result;
    VariantInit(&result);
    std::wstring text;
    if (SUCCEEDED(element->GetCachedPropertyValue(property, &result)) && result.vt == VT_BSTR && result.bstrVal)
        text.assign(result.bstrVal, SysStringLen(result.bstrVal));
    VariantClear(&result);
    return text;
}

bool ActionType(CONTROLTYPEID type) {
    switch (type) {
    case UIA_ButtonControlTypeId:
    case UIA_CheckBoxControlTypeId:
    case UIA_ComboBoxControlTypeId:
    case UIA_EditControlTypeId:
    case UIA_HyperlinkControlTypeId:
    case UIA_ListItemControlTypeId:
    case UIA_MenuItemControlTypeId:
    case UIA_RadioButtonControlTypeId:
    case UIA_SliderControlTypeId:
    case UIA_TabItemControlTypeId:
    case UIA_SplitButtonControlTypeId:
        return true;
    default:
        return false;
    }
}

BOOL CALLBACK FindTray(HWND child, LPARAM parameter) {
    auto* rectangles = reinterpret_cast<std::vector<RECT>*>(parameter);
    wchar_t name[96]{};
    if (IsWindowVisible(child) && GetClassNameW(child, name, static_cast<int>(std::size(name))) &&
        !std::wcscmp(name, L"TrayNotifyWnd")) {
        RECT rect{};
        if (GetWindowRect(child, &rect) && rect.right > rect.left && rect.bottom > rect.top)
            rectangles->push_back(rect);
    }
    return TRUE;
}

bool Contains(const RECT& outer, const RECT& inner) {
    return outer.left <= inner.left && outer.top <= inner.top &&
           outer.right >= inner.right && outer.bottom >= inner.bottom;
}

Layout Scan(IUIAutomationCondition* controlsCondition,
            IUIAutomationCacheRequest* cache, const Subscription& subscription,
            std::uint64_t generation) {
    Layout result;
    result.taskbar = subscription.hwnd;
    result.processId = subscription.pid;
    result.generation = generation;
    if (!IsTaskbar(result.taskbar) || !GetWindowRect(result.taskbar, &result.windowRect)) {
        result.error = L"Taskbar window disappeared";
        return result;
    }
    DWORD pid{};
    GetWindowThreadProcessId(result.taskbar, &pid);
    if (pid != result.processId) {
        result.error = L"Taskbar window identity changed";
        return result;
    }
    const LONG width = result.windowRect.right - result.windowRect.left;
    const LONG height = result.windowRect.bottom - result.windowRect.top;
    if (width <= 0 || height <= 0 || height > width / 2 || !IsWindowVisible(result.taskbar)) {
        result.error = L"Taskbar is hidden or its geometry is unsupported";
        return result;
    }
    ComPtr<IUIAutomationElementArray> elements;
    const HRESULT hr = subscription.root->FindAllBuildCache(TreeScope_Descendants,
        controlsCondition, cache, &elements);
    if (FAILED(hr)) {
        result.error = HresultMessage(L"UI Automation layout query failed", hr);
        return result;
    }
    int count{};
    if (!elements || FAILED(elements->get_Length(&count)) || count < 1 || count > 4096) {
        result.error = L"UI Automation returned an empty or excessive taskbar tree";
        return result;
    }

    std::vector<RECT> trayRectangles;
    EnumChildWindows(result.taskbar, FindTray, reinterpret_cast<LPARAM>(&trayRectangles));
    unsigned actionableOutsideTray = 0;
    for (int index = 0; index < count; ++index) {
        ComPtr<IUIAutomationElement> element;
        if (FAILED(elements->GetElement(index, &element)) || !element) {
            result.error = L"UI Automation returned an incomplete taskbar tree";
            return result;
        }
        CONTROLTYPEID type{};
        RECT bounds{};
        if (FAILED(element->get_CachedControlType(&type)) ||
            FAILED(element->get_CachedBoundingRectangle(&bounds))) {
            result.error = L"UI Automation control geometry is unavailable";
            return result;
        }
        bool focusable{}, invoke{}, toggle{}, expand{}, selection{}, control{};
        CachedBool(element.Get(), UIA_IsKeyboardFocusablePropertyId, focusable);
        CachedBool(element.Get(), UIA_IsInvokePatternAvailablePropertyId, invoke);
        CachedBool(element.Get(), UIA_IsTogglePatternAvailablePropertyId, toggle);
        CachedBool(element.Get(), UIA_IsExpandCollapsePatternAvailablePropertyId, expand);
        CachedBool(element.Get(), UIA_IsSelectionItemPatternAvailablePropertyId, selection);
        CachedBool(element.Get(), UIA_IsControlElementPropertyId, control);
        const bool container = type == UIA_PaneControlTypeId || type == UIA_GroupControlTypeId ||
            type == UIA_ToolBarControlTypeId || type == UIA_ListControlTypeId ||
            type == UIA_MenuControlTypeId || type == UIA_WindowControlTypeId ||
            type == UIA_TabControlTypeId;
        const bool actionable = ActionType(type) || (focusable && !container && !(type == UIA_CustomControlTypeId && bounds.right - bounds.left > width * 3 / 4)) || invoke || toggle || expand || selection;
        const auto automationId = CachedText(element.Get(), UIA_AutomationIdPropertyId);
        const auto className = CachedText(element.Get(), UIA_ClassNamePropertyId);
        // Keep a small unknown custom control even when its provider does not
        // advertise an action pattern. Large layout panes are not input islands.
        const bool custom = type == UIA_CustomControlTypeId && control &&
            (!automationId.empty() || !className.empty()) &&
            bounds.right - bounds.left <= (std::max)(height * 6, LONG{240});
        if (!actionable && !custom) continue;
        RECT clipped{};
        if (!IntersectRect(&clipped, &bounds, &result.windowRect)) continue;
        // IsOffscreen is intentionally not a filter: providers may report it
        // for controls clipped by the previously installed window region.
        if (clipped.right - clipped.left > width * 3 / 4) {
            result.error = L"An actionable control spans most of the taskbar; refusing to guess";
            return result;
        }
        result.controls.push_back(clipped);
        if (actionable && std::none_of(trayRectangles.begin(), trayRectangles.end(),
            [&](const RECT& tray) { return Contains(tray, clipped); })) ++actionableOutsideTray;
    }
    // Preserve the native tray as a whole if available. The clock, input
    // indicator and shell extensions are not uniformly exposed across builds.
    for (const RECT& tray : trayRectangles) {
        RECT clipped{};
        if (IntersectRect(&clipped, &tray, &result.windowRect)) result.controls.push_back(clipped);
    }
    if (!actionableOutsideTray || result.controls.empty()) {
        result.error = L"No reliable taskbar application controls were exposed; leaving the taskbar intact";
        result.controls.clear();
        return result;
    }
    RECT current{};
    if (!GetWindowRect(result.taskbar, &current) || !EqualRect(&current, &result.windowRect)) {
        result.error = L"Taskbar moved during the layout query";
        result.controls.clear();
        return result;
    }
    // Eliminate duplicate/contained islands without merging intervening gaps.
    for (std::size_t i = 0; i < result.controls.size();) {
        bool redundant = false;
        for (std::size_t j = 0; j < result.controls.size(); ++j) {
            if (i != j && Contains(result.controls[j], result.controls[i]) &&
                (!EqualRect(&result.controls[j], &result.controls[i]) || j < i)) {
                redundant = true;
                break;
            }
        }
        if (redundant) result.controls.erase(result.controls.begin() + static_cast<std::ptrdiff_t>(i));
        else ++i;
    }
    result.valid = true;
    return result;
}
}

struct UiaScanner::Impl {
    struct State {
        std::shared_ptr<NotifyState> notify = std::make_shared<NotifyState>();
        UINT resultMessage{};
        HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE request = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        std::mutex mutex;
        std::vector<HWND> requested;
        std::vector<Layout> results;
        std::uint64_t generation{};
        std::uint64_t requestSerial{};
        std::uint64_t publishedGeneration = UINT64_MAX;
        ~State() { if (stop) CloseHandle(stop); if (request) CloseHandle(request); }
    };
    std::shared_ptr<State> state;
    std::thread worker;

    static void Run(std::shared_ptr<State> state) {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ComPtr<IUIAutomation> automation;
        HRESULT creation = FAILED(initialized) ? initialized :
            CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER,
                IID_PPV_ARGS(&automation));
        ComPtr<IUIAutomation2> automation2;
        if (automation && SUCCEEDED(automation.As(&automation2))) {
            automation2->put_ConnectionTimeout(700);
            automation2->put_TransactionTimeout(1200);
            automation2->put_AutoSetFocus(FALSE);
        }
        ComPtr<IUIAutomationCacheRequest> cache;
        ComPtr<IUIAutomationCondition> controlsCondition;
        if (automation) {
            creation = automation->CreateCacheRequest(&cache);
            if (SUCCEEDED(creation)) creation = automation->get_ControlViewCondition(&controlsCondition);
            if (SUCCEEDED(creation)) creation = cache->put_TreeScope(TreeScope_Element);
            if (SUCCEEDED(creation)) creation = cache->put_AutomationElementMode(AutomationElementMode_None);
            constexpr PROPERTYID properties[] = {
                UIA_BoundingRectanglePropertyId, UIA_ControlTypePropertyId,
                UIA_IsKeyboardFocusablePropertyId, UIA_IsControlElementPropertyId,
                UIA_IsInvokePatternAvailablePropertyId, UIA_IsTogglePatternAvailablePropertyId,
                UIA_IsExpandCollapsePatternAvailablePropertyId, UIA_IsSelectionItemPatternAvailablePropertyId,
                UIA_AutomationIdPropertyId, UIA_ClassNamePropertyId
            };
            for (const auto property : properties)
                if (SUCCEEDED(creation)) creation = cache->AddProperty(property);
        }
        ComPtr<ChangeHandler> handler;
        handler.Attach(new ChangeHandler(state->notify));
        std::vector<Subscription> subscriptions;
        auto unsubscribe = [&](Subscription& subscription) {
            if (subscription.structure)
                automation->RemoveStructureChangedEventHandler(subscription.root.Get(), handler.Get());
            if (subscription.properties)
                automation->RemovePropertyChangedEventHandler(subscription.root.Get(), handler.Get());
        };
        const HANDLE waits[] = {state->stop, state->request};
        while (WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
            std::vector<HWND> requested;
            std::uint64_t generation{}, serial{};
            {
                std::lock_guard lock(state->mutex);
                requested = state->requested;
                generation = state->generation;
                serial = state->requestSerial;
            }
            std::erase_if(subscriptions, [&](Subscription& item) {
                DWORD pid{};
                GetWindowThreadProcessId(item.hwnd, &pid);
                if (pid != item.pid || std::find(requested.begin(), requested.end(), item.hwnd) == requested.end()) {
                    unsubscribe(item);
                    return true;
                }
                return false;
            });
            std::vector<Layout> results;
            for (HWND hwnd : requested) {
                if (WaitForSingleObject(state->stop, 0) == WAIT_OBJECT_0) break;
                Layout failure;
                failure.taskbar = hwnd;
                failure.generation = generation;
                GetWindowThreadProcessId(hwnd, &failure.processId);
                GetWindowRect(hwnd, &failure.windowRect);
                if (FAILED(creation)) {
                    failure.error = HresultMessage(L"UI Automation initialization failed", creation);
                    results.push_back(std::move(failure));
                    continue;
                }
                auto found = std::find_if(subscriptions.begin(), subscriptions.end(),
                    [&](const Subscription& item) { return item.hwnd == hwnd; });
                if (found == subscriptions.end()) {
                    Subscription item;
                    item.hwnd = hwnd;
                    item.pid = failure.processId;
                    const HRESULT hr = automation->ElementFromHandle(hwnd, &item.root);
                    if (FAILED(hr) || !item.root) {
                        failure.error = HresultMessage(L"Taskbar UI Automation root unavailable", hr);
                        results.push_back(std::move(failure));
                        continue;
                    }
                    item.structure = SUCCEEDED(automation->AddStructureChangedEventHandler(
                        item.root.Get(), TreeScope_Subtree, nullptr, handler.Get()));
                    PROPERTYID properties[] = {UIA_BoundingRectanglePropertyId, UIA_IsOffscreenPropertyId};
                    item.properties = SUCCEEDED(automation->AddPropertyChangedEventHandlerNativeArray(
                        item.root.Get(), TreeScope_Subtree, nullptr, handler.Get(), properties, static_cast<int>(std::size(properties))));
                    subscriptions.push_back(std::move(item));
                    found = subscriptions.end() - 1;
                }
                if (!found->structure || !found->properties) {
                    failure.error = L"Taskbar change notifications could not be registered; leaving the taskbar intact";
                    results.push_back(std::move(failure));
                    unsubscribe(*found);
                    subscriptions.erase(found);
                    continue;
                }
                results.push_back(Scan(controlsCondition.Get(), cache.Get(), *found, generation));
            }
            bool publish{};
            {
                std::lock_guard lock(state->mutex);
                if (serial == state->requestSerial) {
                    state->results = std::move(results);
                    state->publishedGeneration = generation;
                    publish = true;
                }
            }
            if (publish)
                if (const HWND target = state->notify->window.load()) PostMessageW(target, state->resultMessage, 0, 0);
        }
        for (auto& item : subscriptions) unsubscribe(item);
        subscriptions.clear();
        handler.Reset();
        cache.Reset();
        controlsCondition.Reset();
        automation2.Reset();
        automation.Reset();
        if (SUCCEEDED(initialized)) CoUninitialize();
    }
};

UiaScanner::UiaScanner(HWND notifyWindow, UINT dirtyMessage, UINT resultMessage) : impl_(std::make_unique<Impl>()) {
    impl_->state = std::make_shared<Impl::State>();
    impl_->state->notify->window = notifyWindow;
    impl_->state->notify->dirtyMessage = dirtyMessage;
    impl_->state->resultMessage = resultMessage;
    if (impl_->state->stop && impl_->state->request)
        impl_->worker = std::thread(&Impl::Run, impl_->state);
}

UiaScanner::~UiaScanner() {
    impl_->state->notify->window = nullptr;
    SetEvent(impl_->state->stop);
    if (impl_->worker.joinable()) {
        // Provider timeouts normally make this immediate. A broken third-party
        // provider must not hold the tray UI open indefinitely during shutdown.
        if (WaitForSingleObject(impl_->worker.native_handle(), 2500) == WAIT_OBJECT_0)
            impl_->worker.join();
        else
            impl_->worker.detach(); // All outstanding work owns shared State.
    }
}

void UiaScanner::AcknowledgeDirty() {
    impl_->state->notify->dirtyPosted = false;
}

void UiaScanner::Request(std::vector<HWND> taskbars, std::uint64_t generation) {
    {
        std::lock_guard lock(impl_->state->mutex);
        impl_->state->requested = std::move(taskbars);
        impl_->state->generation = generation;
        ++impl_->state->requestSerial;
    }
    if (impl_->state->request) SetEvent(impl_->state->request);
}

std::vector<Layout> UiaScanner::TakeResults(std::uint64_t* generation) {
    std::lock_guard lock(impl_->state->mutex);
    if (generation) *generation = impl_->state->publishedGeneration;
    impl_->state->publishedGeneration = UINT64_MAX;
    return std::exchange(impl_->state->results, {});
}
}
