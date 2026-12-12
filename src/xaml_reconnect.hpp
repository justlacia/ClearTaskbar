// SPDX-License-Identifier: MIT
#pragma once
#include <windows.h>
#include <string>

namespace cleartaskbar {
// One listener per interactive Explorer process. Only a session GUID crosses
// this mailbox. The regular per-controller channel holds all mutable state.
class XamlReconnect {
    HANDLE mapping_{}, signal_{};
    GUID* request_{};
    static std::wstring Name(DWORD pid) {
        return L"Local\\ClearTaskbar.Xaml.Reconnect.1." + std::to_wstring(pid);
    }
public:
    XamlReconnect() = default;
    XamlReconnect(const XamlReconnect&) = delete;
    XamlReconnect& operator=(const XamlReconnect&) = delete;
    ~XamlReconnect() {
        if (request_) UnmapViewOfFile(request_);
        if (signal_) CloseHandle(signal_);
        if (mapping_) CloseHandle(mapping_);
    }
    bool Listen() {
        const auto name = Name(GetCurrentProcessId());
        mapping_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                      0, sizeof(GUID), name.c_str());
        if (!mapping_ || GetLastError() == ERROR_ALREADY_EXISTS) return false;
        request_ = static_cast<GUID*>(MapViewOfFile(mapping_, FILE_MAP_READ, 0, 0, sizeof(GUID)));
        if (!request_) return false;
        signal_ = CreateEventW(nullptr, FALSE, FALSE, (name + L".request").c_str());
        return signal_ && GetLastError() != ERROR_ALREADY_EXISTS;
    }
    bool Wait(GUID& id, DWORD timeout = INFINITE) const noexcept {
        if (WaitForSingleObject(signal_, timeout) != WAIT_OBJECT_0) return false;
        id = *request_;
        return true;
    }
    static bool Send(DWORD pid, const GUID& id) {
        const auto name = Name(pid);
        XamlReconnect client;
        client.signal_ = OpenEventW(EVENT_MODIFY_STATE, FALSE, (name + L".request").c_str());
        if (!client.signal_) return false;
        client.mapping_ = OpenFileMappingW(FILE_MAP_WRITE, FALSE, name.c_str());
        if (!client.mapping_) return false;
        client.request_ = static_cast<GUID*>(MapViewOfFile(client.mapping_, FILE_MAP_WRITE, 0, 0, sizeof(GUID)));
        if (!client.request_) return false;
        *client.request_ = id;
        return SetEvent(client.signal_) != FALSE;
    }
};
}
