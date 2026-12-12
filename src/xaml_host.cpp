// SPDX-License-Identifier: MIT
#include "xaml_bridge.hpp"
#include <xamlom.h>
#include "xaml_compat.hpp"
#include "xaml_reconnect.hpp"
#include <string>
#include <new>
#include <vector>
#include <cstring>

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
    HANDLE worker = nullptr, payloadLock = nullptr;
    bool ownsConnection{};
    GUID session{};
    UINT64 skip{};
    unsigned firstEndpoint = 1;
    volatile LONG selectedEndpoint{};
    XamlSharedState* shared = nullptr;
    volatile LONG attachmentSucceeded = 0;
    std::wstring base, directory, payload;
    ~State() {
        if (shared) UnmapViewOfFile(shared);
        Close(mapping); Close(changed); Close(ready); Close(restored); Close(worker);
        // XAML diagnostics may pin the DLL in Explorer. Deletion can consequently
        // fail until Explorer exits; do not terminate Explorer to remove a file.
        Close(payloadLock);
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
        // A compatible listener can reuse the original diagnostics service
        // without initializing XAML Diagnostics a second time in Explorer.
        try {
            if (XamlReconnect::Send(self->shared->targetPid, self->session)) {
                InterlockedExchange(&self->attachmentSucceeded, 1);
                if (WaitForSingleObject(self->ready, 5000) != WAIT_OBJECT_0) {
                    InterlockedCompareExchange(&self->shared->lastError,
                        HRESULT_FROM_WIN32(ERROR_TIMEOUT), E_PENDING);
                    self->Notify();
                }
                return 0;
            }
        } catch (...) {
            InterlockedExchange(&self->shared->lastError, E_OUTOFMEMORY);
            self->Notify();
            return 0;
        }
        HRESULT result = CheckXamlVersion(self->shared->targetPid, self->payload.c_str(), self->ownsConnection);
        if (FAILED(result)) {
            InterlockedExchange(&self->shared->lastError, result);
            self->Notify();
            return 0;
        }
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
                for (unsigned offset = 0; offset < 64 && !self->shared->stopping; ++offset) {
                    const unsigned i = 1 + (self->firstEndpoint - 1 + offset) % 64;
                    if (self->skip & (1ull << (i-1))) continue;
                    const std::wstring endpoint = L"VisualDiagConnection" + std::to_wstring(i);
                    result = initialize(endpoint.c_str(), self->shared->targetPid, L"",
                        self->payload.c_str(), kXamlPayloadClsid, self->base.c_str());
                    if (SUCCEEDED(result)) InterlockedExchange(&self->selectedEndpoint, i);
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
            InterlockedCompareExchange(&self->shared->lastError, result, E_PENDING);
            self->Notify();
        }
        if (SUCCEEDED(apartment)) CoUninitialize();
        return 0;
    }
};

XamlBridge::XamlBridge() = default;
XamlBridge::~XamlBridge() { Stop(); }

bool XamlBridge::HasNextCandidate() const noexcept {
    if (!state_ || !state_->selectedEndpoint) return false;
    return (visited_ | (1ull << (state_->selectedEndpoint - 1))) != UINT64_MAX;
}
HRESULT XamlBridge::Start(HWND owner, DWORD explorerPid, bool enabled) noexcept {
    const bool continuing = candidatePid_ == explorerPid;
    if (!continuing) { visited_ = 0; candidatePid_ = explorerPid; }
    unsigned first = 1;
    if (continuing && state_ && state_->shared->targetPid == explorerPid && !AppliedCount() &&
        LastError() == HRESULT_FROM_WIN32(ERROR_NOT_FOUND) && state_->selectedEndpoint)
    {
        visited_ |= 1ull << (state_->selectedEndpoint - 1);
        first = 1 + static_cast<unsigned>(state_->selectedEndpoint) % 64;
    }
    const bool ownsConnection = state_ && state_->shared->targetPid == explorerPid &&
        (state_->ownsConnection || state_->attachmentSucceeded);
    if (state_ && FAILED(Stop())) return error_;
    try {
        if (!explorerPid || !IsWindow(owner)) return error_ = E_INVALIDARG;
        auto state = std::make_shared<State>();
        state->ownsConnection = ownsConnection;
        state->firstEndpoint = first;
        state->skip = visited_;
        GUID id{};
        HRESULT hr = CoCreateGuid(&id);
        if (FAILED(hr)) return error_ = hr;
        state->session = id;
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
        const HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(kXamlPayloadResource), RT_RCDATA);
        if (!resource) return error_ = WinError();
        const HGLOBAL loaded = LoadResource(nullptr, resource);
        const void* data = loaded ? LockResource(loaded) : nullptr;
        const DWORD size = SizeofResource(nullptr, resource);
        if (!data || !size) return error_ = HRESULT_FROM_WIN32(ERROR_RESOURCE_DATA_NOT_FOUND);
        // Choose a reusable name per payload version. Compare every byte before
        // loading and hold a read lock through attachment (the hash is only a name).
        const auto bytes = static_cast<const BYTE*>(data);
        UINT64 hash = 14695981039346656037ull;
        for (DWORD i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 1099511628211ull;
        const auto directory = std::wstring(temp) + L"ClearTaskbar-Xaml-" + std::to_wstring(hash);
        if (!CreateDirectoryW(directory.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
            return error_ = WinError();
        if (GetFileAttributesW(directory.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) return error_ = E_ACCESSDENIED;
        const auto payload = directory + L"\\ClearTaskbar.Xaml.dll";
        if (GetFileAttributesW(payload.c_str()) == INVALID_FILE_ATTRIBUTES) {
            const auto staging = directory + L"\\" + guid + L".tmp";
            HANDLE file = CreateFileW(staging.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                FILE_ATTRIBUTE_TEMPORARY, nullptr);
            if (file == INVALID_HANDLE_VALUE) return error_ = WinError();
            DWORD written = 0;
            const BOOL ok = WriteFile(file, data, size, &written, nullptr);
            const DWORD writeError = GetLastError();
            CloseHandle(file);
            if (!ok || written != size) {
                DeleteFileW(staging.c_str());
                return error_ = HRESULT_FROM_WIN32(ok ? ERROR_WRITE_FAULT : writeError);
            }
            if (!MoveFileExW(staging.c_str(), payload.c_str(), MOVEFILE_WRITE_THROUGH)) {
                const DWORD moveError = GetLastError();
                DeleteFileW(staging.c_str());
                if (moveError != ERROR_ALREADY_EXISTS && moveError != ERROR_FILE_EXISTS)
                    return error_ = HRESULT_FROM_WIN32(moveError);
            }
        }
        state->payloadLock = CreateFileW(payload.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (state->payloadLock == INVALID_HANDLE_VALUE) return error_ = WinError();
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(state->payloadLock, &info) ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || info.nFileSizeHigh ||
            info.nFileSizeLow != size) return error_ = E_FAIL;
        std::vector<BYTE> verified(size);
        DWORD read{};
        if (!ReadFile(state->payloadLock, verified.data(), size, &read, nullptr) ||
            read != size || std::memcmp(data, verified.data(), size)) return error_ = E_FAIL;
        state->payload = payload;
        state->directory = directory;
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
