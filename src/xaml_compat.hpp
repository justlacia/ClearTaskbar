#pragma once
#include <windows.h>
#include <tlhelp32.h>

namespace cleartaskbar {
inline constexpr HRESULT kPreviousXamlVersion = HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH);

// XAML Diagnostics can retain the previous helper after a normal exit.
// Only the controller that started the connection may try another endpoint.
inline HRESULT CheckXamlVersion(DWORD pid, const wchar_t* expectedPath, bool ownsConnection) noexcept {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
    if (snapshot == INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());
    MODULEENTRY32W module{};
    module.dwSize = sizeof(module);
    HRESULT result = S_OK;
    BOOL found = Module32FirstW(snapshot, &module);
    while (found) {
        if (_wcsicmp(module.szModule, L"ClearTaskbar.Xaml.dll") == 0 &&
            (!ownsConnection || _wcsicmp(module.szExePath, expectedPath) != 0)) {
            result = kPreviousXamlVersion;
            break;
        }
        found = Module32NextW(snapshot, &module);
    }
    if (!found && GetLastError() != ERROR_NO_MORE_FILES)
        result = HRESULT_FROM_WIN32(GetLastError());
    CloseHandle(snapshot);
    return result;
}
}
