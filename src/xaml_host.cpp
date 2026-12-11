// SPDX-License-Identifier: MIT
#include "xaml_bridge.hpp"
#include <xamlom.h>
#include <string>
#include <new>

namespace cleartaskbar {
namespace {
HRESULT WinError() noexcept { return HRESULT_FROM_WIN32(GetLastError()); }
void Close(HANDLE& handle) noexcept {
    if (handle && handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
    handle = nullptr;
}
}

struct XamlBridge::State {
    HANDLE mapping = nullptr, changed = nullptr, ready = nullptr, restored = nullptr;
    HANDLE worker = nullptr;
    XamlSharedState* shared = nullptr;
    volatile LONG attachmentSucceeded = 0;
    std::wstring base, directory, payload;
    ~State() {
        if (shared) UnmapViewOfFile(shared);
        Close(mapping); Close(changed); Close(ready); Close(restored); Close(worker);
        // XAML diagnostics may pin the DLL in Explorer. Deletion can consequently
        // fail until Explorer exits; do not terminate Explorer to remove a file.
        if (!payload.empty()) DeleteFileW(payload.c_str());
        if (!directory.empty()) RemoveDirectoryW(directory.c_str());
    }
    void Notify() noexcept {
        if (!shared) return;
        const auto window = reinterpret_cast<HWND>(shared->ownerWindow);
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        if (pid == shared->ownerPid && !shared->stopping)
            PostMessageW(window, kXamlStatusMessage, 0, 0);
    }
    static DWORD WINAPI Attach(void* raw) noexcept {
        std::unique_ptr<std::shared_ptr<State>> holder(
            static_cast<std::shared_ptr<State>*>(raw));
        auto self = *holder;
        holder.reset();
        HRESULT result = E_FAIL;
        const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        HMODULE xaml = LoadLibraryExW(L"Windows.UI.Xaml.dll", nullptr,
                                     LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!xaml) result = WinError();
        else {
            const auto initialize = reinterpret_cast<decltype(&InitializeXamlDiagnosticsEx)>(
                GetProcAddress(xaml, "InitializeXamlDiagnosticsEx"));
            if (!initialize) result = WinError();
            else {
              try {
                // Endpoint naming is a shell/XAML implementation detail, not a
                // Windows compatibility contract. Bounded attempts, no polling.
                for (unsigned i = 1; i <= 64 && !self->shared->stopping; ++i) {
                    const std::wstring endpoint = L"VisualDiagConnection" + std::to_wstring(i);
                    result = initialize(endpoint.c_str(), self->shared->targetPid, L"",
                        self->payload.c_str(), kXamlPayloadClsid, self->base.c_str());
                    if (result != HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) break;
                }
                if (SUCCEEDED(result)) {
                    InterlockedExchange(&self->attachmentSucceeded, 1);
                    HANDLE events[]{self->ready, self->restored};
                    const DWORD wait = WaitForMultipleObjects(2, events, FALSE, 5000);
                    if (wait == WAIT_OBJECT_0) result = self->shared->lastError;
                    else if (!self->shared->stopping)
                        result = HRESULT_FROM_WIN32(wait == WAIT_TIMEOUT ? ERROR_TIMEOUT : GetLastError());
                }
              } catch (...) { result = E_OUTOFMEMORY; }
            }
            FreeLibrary(xaml);
        }
        if (!self->shared->stopping) {
            InterlockedExchange(&self->shared->lastError, result);
            self->Notify();
        }
        if (SUCCEEDED(apartment)) CoUninitialize();
        return 0;
    }
};

XamlBridge::XamlBridge() = default;
XamlBridge::~XamlBridge() { Stop(); }

HRESULT XamlBridge::Start(HWND owner, DWORD explorerPid, bool enabled) noexcept {
    Stop();
    try {
        if (!explorerPid || !IsWindow(owner)) return error_ = E_INVALIDARG;
        auto state = std::make_shared<State>();
        GUID id{};
        HRESULT hr = CoCreateGuid(&id);
        if (FAILED(hr)) return error_ = hr;
        wchar_t guid[40]{};
        StringFromGUID2(id, guid, 40);
        state->base = L"Local\\ClearTaskbar.Xaml." + std::wstring(guid);
        state->mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
            0, sizeof(XamlSharedState), (state->base + L".map").c_str());
        if (!state->mapping) return error_ = WinError();
        state->shared = static_cast<XamlSharedState*>(MapViewOfFile(state->mapping,
            FILE_MAP_ALL_ACCESS, 0, 0, sizeof(XamlSharedState)));
        if (!state->shared) return error_ = WinError();
        *state->shared = {kXamlMagic, 1, GetCurrentProcessId(), explorerPid,
            reinterpret_cast<UINT64>(owner), enabled ? 1 : 0, 0, 0, E_PENDING};
        state->changed = CreateEventW(nullptr, FALSE, FALSE, (state->base + L".changed").c_str());
        state->ready = CreateEventW(nullptr, TRUE, FALSE, (state->base + L".ready").c_str());
        state->restored = CreateEventW(nullptr, TRUE, FALSE, (state->base + L".restored").c_str());
        if (!state->changed || !state->ready || !state->restored) return error_ = WinError();

        wchar_t temp[MAX_PATH + 1]{};
        const DWORD count = GetTempPathW(MAX_PATH, temp);
        if (!count || count >= MAX_PATH) return error_ = HRESULT_FROM_WIN32(ERROR_BAD_PATHNAME);
        state->directory = std::wstring(temp) + L"ClearTaskbar-" + guid;
        if (!CreateDirectoryW(state->directory.c_str(), nullptr)) return error_ = WinError();
        state->payload = state->directory + L"\\ClearTaskbar.Xaml.dll";
        const HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(kXamlPayloadResource), RT_RCDATA);
        if (!resource) return error_ = WinError();
        const HGLOBAL loaded = LoadResource(nullptr, resource);
        const void* data = loaded ? LockResource(loaded) : nullptr;
        const DWORD size = SizeofResource(nullptr, resource);
        if (!data || !size) return error_ = HRESULT_FROM_WIN32(ERROR_RESOURCE_DATA_NOT_FOUND);
        HANDLE file = CreateFileW(state->payload.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
            nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY, nullptr);
        if (file == INVALID_HANDLE_VALUE) return error_ = WinError();
        DWORD written = 0;
        const BOOL ok = WriteFile(file, data, size, &written, nullptr);
        const DWORD writeError = GetLastError();
        CloseHandle(file);
        if (!ok || written != size) return error_ = HRESULT_FROM_WIN32(ok ? ERROR_WRITE_FAULT : writeError);
        auto argument = std::make_unique<std::shared_ptr<State>>(state);
        state->worker = CreateThread(nullptr, 0, State::Attach, argument.get(), 0, nullptr);
        if (!state->worker) return error_ = WinError();
        argument.release();
        state_ = std::move(state);
        return error_ = E_PENDING;
    } catch (...) { return error_ = E_OUTOFMEMORY; }
}

void XamlBridge::SetEnabled(bool enabled) noexcept {
    if (state_ && state_->shared && !state_->shared->stopping) {
        const LONG desired = enabled ? 1 : 0;
        if (InterlockedExchange(&state_->shared->enabled, desired) != desired)
            SetEvent(state_->changed);
    }
}
HRESULT XamlBridge::Stop() noexcept {
    auto state = std::move(state_);
    if (!state || !state->shared) return error_;
    InterlockedExchange(&state->shared->enabled, 0);
    InterlockedExchange(&state->shared->stopping, 1);
    SetEvent(state->changed);
    // A blocked InitializeXamlDiagnosticsEx cannot be safely cancelled. The worker
    // owns its state and may outlive this object; it never dereferences this/owner.
    const ULONGLONG deadline = GetTickCount64() + 3000;
    auto remaining = [deadline]() noexcept -> DWORD {
        const auto now = GetTickCount64();
        return now < deadline ? static_cast<DWORD>(deadline - now) : 0;
    };
    DWORD wait = WAIT_OBJECT_0;
    if (WaitForSingleObject(state->ready, 0) != WAIT_OBJECT_0 && state->worker) {
        HANDLE completion[]{state->ready, state->worker};
        wait = WaitForMultipleObjects(2, completion, FALSE, remaining());
        if (wait == WAIT_OBJECT_0 + 1) wait = WAIT_OBJECT_0;
    }
    // Initialization can finish while Stop is waiting. A completed attachment
    // worker is not proof that the payload restored its UI-thread properties.
    if (wait == WAIT_OBJECT_0 &&
        (state->attachmentSucceeded || WaitForSingleObject(state->ready, 0) == WAIT_OBJECT_0))
        wait = WaitForSingleObject(state->restored, remaining());
    return error_ = wait == WAIT_OBJECT_0 ? S_OK : HRESULT_FROM_WIN32(ERROR_TIMEOUT);
}
HRESULT XamlBridge::LastError() const noexcept {
    return state_ && state_->shared ? state_->shared->lastError : error_;
}
LONG XamlBridge::AppliedCount() const noexcept {
    return state_ && state_->shared ? state_->shared->appliedCount : 0;
}
}
