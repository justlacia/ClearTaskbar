#include "xaml_compat.hpp"
#include "xaml_reconnect.hpp"

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 1;
    using cleartaskbar::XamlReconnect;
    GUID sent{}, received{};
    if (XamlReconnect::Send(GetCurrentProcessId(), sent)) return 8;
    {
        XamlReconnect listener;
        if (!listener.Listen()) return 9;
        for (unsigned i = 1; i <= 3; ++i) {
            sent.Data1 = i;
            if (!XamlReconnect::Send(GetCurrentProcessId(), sent)) return 10;
            if (!listener.Wait(received, 1000) || !IsEqualGUID(sent, received)) return 11;
            if (listener.Wait(received, 0)) return 12;
        }
    }
    if (XamlReconnect::Send(GetCurrentProcessId(), sent)) return 13;
    const auto pid = GetCurrentProcessId();
    if (cleartaskbar::CheckXamlVersion(pid, argv[1], false) != S_OK) return 2;
    HMODULE helper = LoadLibraryW(argv[1]);
    if (!helper) return 3;
    wchar_t path[MAX_PATH]{};
    if (!GetModuleFileNameW(helper, path, MAX_PATH)) return 4;
    const auto previous = cleartaskbar::CheckXamlVersion(pid, path, false);
    const auto same = cleartaskbar::CheckXamlVersion(pid, path, true);
    const auto other = cleartaskbar::CheckXamlVersion(pid, L"other-version\\ClearTaskbar.Xaml.dll", true);
    FreeLibrary(helper);
    if (previous != cleartaskbar::kPreviousXamlVersion) return 7;
    if (same != S_OK || other != cleartaskbar::kPreviousXamlVersion) return 5;
    return cleartaskbar::CheckXamlVersion(pid, argv[1], false) == S_OK ? 0 : 6;
}
