#include "resource.h"
#include "regions.hpp"
#include "uia_scanner.hpp"
#include "xaml_bridge.hpp"
#include "xaml_retry.hpp"
#include "xaml_compat.hpp"
#include <shellapi.h>
#include <windowsx.h>
#include <psapi.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace cleartaskbar;
namespace {
constexpr wchar_t kWindowClass[] = L"ClearTaskbar.Controller.1";
constexpr wchar_t kDiagnosticClass[] = L"ClearTaskbar.Diagnostics.1";
constexpr UINT kDirty = WM_APP + 1, kResults = WM_APP + 2, kTray = WM_APP + 3;
constexpr UINT kGuardDead = WM_APP + 4;
constexpr UINT kNativeEvent = WM_APP + 5;
constexpr UINT_PTR kDebounce = 1, kRetry = 2, kDiagnosticTimeout = 3, kSmokeTimeout = 4, kScanTimeout = 5, kXamlRetry = 6, kStaleMask = 7, kLayoutSettled = 8, kAnimationEnd = 9;
enum : UINT { Transparency = 100, ClickThrough, Startup, Restore, Exit };
struct Options { bool transparency = true; bool clickThrough = true; };
std::wstring ExePath() { wchar_t path[32768]{}; GetModuleFileNameW(nullptr, path, 32768); return path; }
std::wstring IniPath() { return (std::filesystem::path(ExePath()).parent_path() / L"ClearTaskbar.ini").wstring(); }
bool IsTaskbar(HWND hwnd) {
    wchar_t cls[128]{};
    return GetClassNameW(hwnd, cls, 128) &&
        (wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0);
}
std::vector<HWND> FindTaskbars(DWORD shellPid) {
    std::vector<HWND> windows;
    // Start can exclude the taskbar from EnumWindows while its HWND is still live.
    for (const auto name : {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"}) {
        HWND previous = nullptr;
        while (HWND window = FindWindowExW(nullptr, previous, name, nullptr)) {
            if (std::find(windows.begin(), windows.end(), window) != windows.end()) break;
            windows.push_back(window);
            previous = window;
        }
    }
    // Other software (including our integration tests) can use the same class.
    std::erase_if(windows, [shellPid](HWND window) {
        DWORD pid{};
        GetWindowThreadProcessId(window, &pid);
        return !shellPid || pid != shellPid;
    });
    return windows;
}
bool AutoHide() {
    APPBARDATA data{sizeof(data)};
    return (SHAppBarMessage(ABM_GETSTATE, &data) & ABS_AUTOHIDE) != 0;
}
bool StableVisible(HWND hwnd) {
    RECT r{}; MONITORINFO mi{sizeof(mi)};
    if (!IsWindowVisible(hwnd) || !GetWindowRect(hwnd, &r) ||
        !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return false;
    // Windows 11 native taskbar is bottom aligned. Moving/hidden bars retain the native full region.
    return r.right > r.left && r.bottom - r.top >= 16 &&
        r.top >= mi.rcMonitor.top && r.bottom <= mi.rcMonitor.bottom + 1 &&
        r.bottom >= mi.rcMonitor.bottom - 1 && r.left >= mi.rcMonitor.left - 1 &&
        r.right <= mi.rcMonitor.right + 1;
}
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
bool StartsWithWindows() {
    wchar_t value[32768]{}; DWORD size = sizeof(value), type{};
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"ClearTaskbar", RRF_RT_REG_SZ, &type, value, &size) != ERROR_SUCCESS) return false;
    return _wcsicmp(value, (L"\"" + ExePath() + L"\"").c_str()) == 0;
}
bool SetStartup(bool enable) {
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    LONG status;
    if (enable) {
        std::wstring command = L"\"" + ExePath() + L"\"";
        status = RegSetValueExW(key, L"ClearTaskbar", 0, REG_SZ,
            reinterpret_cast<const BYTE*>(command.c_str()), static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
    } else {
        status = RegDeleteValueW(key, L"ClearTaskbar");
        if (status == ERROR_FILE_NOT_FOUND) status = ERROR_SUCCESS;
    }
    RegCloseKey(key); return status == ERROR_SUCCESS;
}
HICON MakeIcon() {
    return static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_CLEARTASKBAR),
        IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
}
void CALLBACK WinEvent(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
struct App;
App* gApp{};
struct App {
    HWND hwnd{};
    UINT taskbarCreated{}, quitMessage{}, shellMessage{};
    Options options;
    std::unique_ptr<UiaScanner> scanner;
    RegionGuard guard;
    Regions regions{guard};
    XamlBridge xaml;
    DWORD xamlPid{};
    HICON icon{};
    bool trayAdded{}, timerArmed{}, stopping{}, diagnostic{}, smokeTest{}, scanPending{};
    uint64_t generation{};
    uint64_t refreshCount{}, resultCount{};
    HRESULT restoreResult = S_FALSE;
    int retries{};
    std::wstring diagnosticPath, status = L"Starting";
    std::vector<HWND> windows;
    std::vector<Layout> lastLayouts;
    ULONGLONG animationUntil{};
    std::vector<HWINEVENTHOOK> hooks;
    DWORD hookPid{};
    uint64_t inFlight{};
    unsigned scanRetries{}, xamlRetries{}, layoutRetries{};
    bool retryArmed{}, graceArmed{};
    ULONGLONG retryDue{};
    void BindHooks(DWORD pid) {
        if (diagnostic || pid == hookPid) return;
        for (auto hook : hooks) if (hook) UnhookWinEvent(hook);
        hooks.clear();
        hookPid = pid;
        if (!pid) return;
        for (auto range : {std::pair{EVENT_OBJECT_CREATE, EVENT_OBJECT_HIDE},
                           std::pair{EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER},
                           std::pair{EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE},
                           std::pair{EVENT_OBJECT_STATECHANGE, EVENT_OBJECT_STATECHANGE}})
            hooks.push_back(SetWinEventHook(range.first, range.second, nullptr, WinEvent, pid, 0,
                                               WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS));
    }
    void Save() {
        auto file = IniPath();
        bool ok = WritePrivateProfileStringW(L"ClearTaskbar", L"Transparency", options.transparency ? L"1" : L"0", file.c_str()) != 0;
        ok = WritePrivateProfileStringW(L"ClearTaskbar", L"ClickThrough", options.clickThrough ? L"1" : L"0", file.c_str()) && ok;
        if (!ok) Balloon(L"Settings could not be saved", L"Move ClearTaskbar.exe to a writable folder to keep preferences.");
    }
    void Tray(bool add = false) {
        if (diagnostic) return;
        NOTIFYICONDATAW n{sizeof(n)}; n.hWnd = hwnd; n.uID = 1;
        n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP; n.uCallbackMessage = kTray; n.hIcon = icon;
        std::wstring tip = L"ClearTaskbar: " + status;
        if (options.transparency) {
            tip += xaml.AppliedCount() > 0 ? L"; transparency active" :
                xaml.LastError() == kPreviousXamlVersion ? L"; transparency waits for next sign-in" :
                xaml.LastError() == E_PENDING ? L"; transparency pending" : L"; transparency unavailable";
        } else if (xaml.AppliedCount() > 0) tip += L"; transparency restore pending";
        wcsncpy_s(n.szTip, tip.c_str(), _TRUNCATE);
        trayAdded = Shell_NotifyIconW(add || !trayAdded ? NIM_ADD : NIM_MODIFY, &n) != FALSE;
        if (trayAdded) { n.uVersion = NOTIFYICON_VERSION_4; Shell_NotifyIconW(NIM_SETVERSION, &n); }
    }
    void Balloon(const wchar_t* title, const wchar_t* body) {
        if (!trayAdded) return;
        NOTIFYICONDATAW n{sizeof(n)}; n.hWnd = hwnd; n.uID = 1; n.uFlags = NIF_INFO; n.dwInfoFlags = NIIF_INFO;
        wcsncpy_s(n.szInfoTitle, title, _TRUNCATE); wcsncpy_s(n.szInfo, body, _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &n);
    }
    void Dirty() {
        if (stopping) return;
        ++generation;
        if (!timerArmed) { timerArmed = true; SetTimer(hwnd, kDebounce, 80, nullptr); }
    }
    bool ApplyLayout(const Layout& layout) {
        if (GetTickCount64() >= animationUntil)
            return regions.Apply(layout.taskbar, layout.processId, layout.windowRect, layout.controls, AutoHide());

        // A centered group shifts by half a button when an app joins or leaves.
        // Allow one button of travel, scaled to the physical taskbar height.
        const RECT bar = layout.windowRect;
        const LONG margin = bar.bottom - bar.top;
        auto controls = layout.controls;
        for (auto& rect : controls) {
            if (rect.right == bar.right && rect.left > bar.left + (bar.right - bar.left) / 2)
                continue;
            rect.left -= std::min(margin, rect.left - bar.left);
            rect.right += std::min(margin, bar.right - rect.right);
        }
        return regions.Apply(layout.taskbar, layout.processId, bar, controls, AutoHide());
    }
    void WindowListChanged() {
        LayoutChanged();
        if (!regions.Count() || !guard.Healthy()) return;
        // Expand immediately, before the debounced UIA scan reaches the UI thread.
        // The next scan after the deadline restores precise click-through bounds.
        if (!SetTimer(hwnd, kAnimationEnd, 200, nullptr)) return;
        animationUntil = GetTickCount64() + 200;
        for (const auto& layout : lastLayouts) {
            if (layout.valid && regions.Contains(layout.taskbar) && StableVisible(layout.taskbar))
                ApplyLayout(layout);
        }
    }
    void LayoutChanged() {
        Dirty();
        // Explorer may report a change before centered buttons finish moving.
        // Coalesce bursts into one final measurement after the animation.
        if (options.clickThrough && !diagnostic && !stopping)
            SetTimer(hwnd, kLayoutSettled, 400, nullptr);
    }
    void SuspendMasks() {
        for (HWND window : windows) regions.Suspend(window);
    }
    void Refresh() {
        ++refreshCount;
        KillTimer(hwnd, kDebounce); timerArmed = false;
        DWORD shellPid{};
        GetWindowThreadProcessId(GetShellWindow(), &shellPid);
        windows = FindTaskbars(shellPid);
        regions.Retain(windows);
        BindHooks(shellPid);
        if (windows.empty()) {
            scanPending = false; KillTimer(hwnd, kScanTimeout);
            scanner->Request({}, generation);
            lastLayouts.clear();
            if (!shellPid || shellPid != xamlPid) {
                xaml.Stop();
                xamlPid = 0;
            }
            status = L"Waiting for Explorer"; Tray();
            if (diagnostic) { WriteReport({}); DestroyWindow(hwnd); return; }
            // Bounded startup/restart recovery only; no periodic idle polling.
            if (++retries <= 6) SetTimer(hwnd, kRetry, 1000, nullptr);
            return;
        }
        retries = 0; KillTimer(hwnd, kRetry);
        if (!diagnostic && options.transparency) {
            if (xamlPid != shellPid) {
                xamlPid = shellPid;
                xaml.Start(hwnd, shellPid, true);
                ScheduleXamlRetry();
            }
            else xaml.SetEnabled(true);
        }
        if (diagnostic || options.clickThrough) {
            if (!diagnostic && !guard.Healthy()) {
                regions.RestoreAll();
                if (!guard.Start(hwnd, kGuardDead)) {
                    status = L"Recovery process unavailable; click-through paused"; Tray(); return;
                }
            }
            std::vector<HWND> visible;
            for (auto window : windows) {
                if (diagnostic || StableVisible(window)) visible.push_back(window);
                else regions.Suspend(window);
            }
            if (scanPending) return; // The outstanding query owns its deadline.
            inFlight = generation;
            scanner->Request(std::move(visible), generation);
            if (!diagnostic && !scanPending) {
                scanPending = true; SetTimer(hwnd, kScanTimeout, 3000, nullptr);
            }
        } else { regions.RestoreAll(); status = L"Click-through off"; Tray(); }
    }
    void ResetRetry() {
        KillTimer(hwnd, kXamlRetry);
        retryArmed = false;
        xamlRetries = 0;
        xaml.ResetCandidates();
    }
    bool Retryable() const {
        const HRESULT hr = xaml.LastError();
        return options.transparency && FAILED(hr) && hr != E_PENDING && hr != kPreviousXamlVersion && !xaml.AppliedCount();
    }
    RetryAction NextRetry() const {
        const HRESULT hr = xaml.LastError();
        const bool nextCandidate = hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND) && xaml.HasNextCandidate();
        return XamlRetryAction(Retryable(), nextCandidate, xamlRetries);
    }
    void ScheduleXamlRetry() {
        const auto action = NextRetry();
        if (!retryArmed && action != RetryAction::stop) {
            const UINT delay = action == RetryAction::nextCandidate ? 1000u : (1500u << xamlRetries);
            retryDue = GetTickCount64() + delay;
            retryArmed = SetTimer(hwnd, kXamlRetry, delay, nullptr) != 0;
        }
    }
    void Results() {
        ++resultCount;
        uint64_t batchGeneration = UINT64_MAX;
        auto layouts = scanner->TakeResults(&batchGeneration);
        if (batchGeneration == UINT64_MAX) return;
        if (scanPending && batchGeneration == inFlight) {
            KillTimer(hwnd, kScanTimeout);
            scanPending = false;
            scanRetries = 0;
            if (batchGeneration != generation) {
                for (const auto& l : layouts) {
                    RECT now{};
                    DWORD pid{};
                    GetWindowThreadProcessId(l.taskbar, &pid);
                    if (!l.valid || pid != l.processId || !StableVisible(l.taskbar) ||
                        !GetWindowRect(l.taskbar, &now) || !EqualRect(&now, &l.windowRect))
                        regions.Suspend(l.taskbar);
                }
                if (regions.Count() && !graceArmed) {
                    graceArmed = SetTimer(hwnd, kStaleMask, 250, nullptr) != 0;
                    if (!graceArmed) SuspendMasks();
                }
                Dirty();
                return;
            }
        }
        if (batchGeneration != generation) return;
        if (diagnostic) { WriteReport(layouts); DestroyWindow(hwnd); return; }
        if (!options.clickThrough || stopping) return;
        KillTimer(hwnd, kScanTimeout); scanPending = false;
        KillTimer(hwnd, kStaleMask); graceArmed = false;
        bool failed = false;
        bool retryLayout = false;
        for (const auto& layout : layouts) {
            if (layout.generation != generation) continue;
            if (!layout.valid || !StableVisible(layout.taskbar)) {
                regions.Suspend(layout.taskbar); failed = true;
                status = layout.error.empty() ? L"Waiting for stable taskbar geometry" : layout.error;
            } else if (!ApplyLayout(layout)) {
                retryLayout = true;
                failed = true; status = regions.Error().empty() ? L"Waiting for current layout" : regions.Error();
            }
        }
        if (!retryLayout) layoutRetries = 0;
        else if (layoutRetries < 2) {
            ++layoutRetries;
            SetTimer(hwnd, kLayoutSettled, 400, nullptr);
        }
        lastLayouts = std::move(layouts);
        if (!failed) status = regions.Count() ? L"Click-through active" : L"Waiting for visible taskbar";
        Tray();
    }
    void FinishSmoke() {
        std::ofstream f(std::filesystem::path(diagnosticPath), std::ios::trunc);
        PROCESS_MEMORY_COUNTERS_EX memory{}; memory.cb = sizeof(memory);
        GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory));
        f << "ClearTaskbar 15-second live smoke test\n"
          << "Taskbars=" << windows.size() << " autoHide=" << AutoHide()
          << " regions=" << regions.Count() << "\n"
          << "XamlHRESULT=0x" << std::hex << static_cast<unsigned long>(xaml.LastError()) << std::dec
          << " appliedBackgrounds=" << xaml.AppliedCount() << "\n"
          << "refreshCount=" << refreshCount << " resultCount=" << resultCount
          << " dirtyGeneration=" << generation << "\n"
          << "mainWorkingSetBytes=" << memory.WorkingSetSize << " mainPrivateBytes=" << memory.PrivateUsage << "\n";
        Shutdown();
        f << "XamlRestoreHRESULT=0x" << std::hex << static_cast<unsigned long>(restoreResult) << std::dec
          << " remainingRegions=" << regions.Count() << "\n";
        f << "Counts are instrumentation, not visual or physical mouse validation.\n";
        f.close();
        DestroyWindow(hwnd);
    }
    void WriteReport(const std::vector<Layout>& layouts) {
        std::ofstream f(std::filesystem::path(diagnosticPath), std::ios::trunc);
        f << "ClearTaskbar diagnostics (read-only)\nTaskbar windows: " << windows.size()
          << "\nAuto-hide: " << AutoHide() << "\nLayouts: " << layouts.size() << "\n";
        for (const auto& l : layouts) {
            f << "Taskbar HWND=" << reinterpret_cast<uintptr_t>(l.taskbar) << " PID=" << l.processId
              << " valid=" << l.valid << " bounds=" << l.windowRect.left << ',' << l.windowRect.top << ','
              << l.windowRect.right << ',' << l.windowRect.bottom << " controls=" << l.controls.size() << "\n";
            for (auto r : l.controls) f << "  " << r.left << ',' << r.top << ',' << r.right << ',' << r.bottom << '\n';
            if (!l.error.empty()) {
                int size = WideCharToMultiByte(CP_UTF8, 0, l.error.c_str(), -1, nullptr, 0, nullptr, nullptr);
                std::string utf8(size, '\0'); WideCharToMultiByte(CP_UTF8, 0, l.error.c_str(), -1, utf8.data(), size, nullptr, nullptr);
                f << "  Error: " << utf8.c_str() << '\n';
            }
        }
    }
    void Menu(POINT pt) {
        HMENU menu = CreatePopupMenu();
        auto item = [&](UINT id, const wchar_t* label, bool checked) { AppendMenuW(menu, MF_STRING | (checked ? MF_CHECKED : 0), id, label); };
        item(Transparency, L"Enable transparency", options.transparency);
        item(ClickThrough, L"Enable click-through", options.clickThrough);
        item(Startup, L"Start with Windows", StartsWithWindows());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, Restore, L"Restore defaults");
        AppendMenuW(menu, MF_STRING, Exit, L"Exit");
        if (pt.x == -1 && pt.y == -1) GetCursorPos(&pt);
        SetForegroundWindow(hwnd);
        UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(menu); PostMessageW(hwnd, WM_NULL, 0, 0);
        switch (command) {
        case Transparency:
            ResetRetry();
            options.transparency = !options.transparency; xaml.SetEnabled(options.transparency);
            // A failed Start may have no IPC state. Explicit re-enable must attach
            // again even though Explorer's PID has not changed.
            if (options.transparency && FAILED(xaml.LastError()) && xaml.LastError() != E_PENDING) xamlPid = 0;
            Save(); Dirty(); break;
        case ClickThrough:
            options.clickThrough = !options.clickThrough;
            if (!options.clickThrough) {
                regions.RestoreAll(); scanner->Request({}, ++generation);
                KillTimer(hwnd, kScanTimeout); scanPending = false;
            }
            Save(); Dirty(); break;
        case Startup:
            if (!SetStartup(!StartsWithWindows())) Balloon(L"Startup setting failed", L"The per-user Windows Run entry could not be changed.");
            break;
        case Restore:
            ResetRetry();
            options = {false, false}; regions.RestoreAll(); xaml.SetEnabled(false);
            scanner->Request({}, ++generation);
            KillTimer(hwnd, kScanTimeout); scanPending = false;
            if (!SetStartup(false)) Balloon(L"Startup setting failed", L"The per-user Windows Run entry could not be removed.");
            Save(); status = regions.Count() ? L"Region restore pending" : L"Click-through off"; Tray(); break;
        case Exit: DestroyWindow(hwnd); break;
        }
    }
    void Shutdown() {
        if (stopping) return; stopping = true;
        for (auto hook : hooks) if (hook) UnhookWinEvent(hook);
        if (shellMessage) DeregisterShellHookWindow(hwnd);
        KillTimer(hwnd, kLayoutSettled);
        KillTimer(hwnd, kAnimationEnd);
        hooks.clear(); KillTimer(hwnd, kDebounce); KillTimer(hwnd, kRetry); KillTimer(hwnd, kDiagnosticTimeout);
        KillTimer(hwnd, kXamlRetry); KillTimer(hwnd, kSmokeTimeout);
        KillTimer(hwnd, kScanTimeout);
        scanner.reset(); regions.RestoreAll(); restoreResult = xaml.Stop(); guard.Stop();
        if (trayAdded) { NOTIFYICONDATAW n{sizeof(n)}; n.hWnd = hwnd; n.uID = 1; Shell_NotifyIconW(NIM_DELETE, &n); }
        if (icon) { DestroyIcon(icon); icon = nullptr; }
    }
};
void CALLBACK WinEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG, DWORD, DWORD) {
    if (!gApp || gApp->stopping || !window) return;
    // Global out-of-context callbacks do no COM work. Events from unrelated apps are ignored.
    bool known = std::find(gApp->windows.begin(), gApp->windows.end(), window) != gApp->windows.end();
    if (known || IsTaskbar(window) || IsTaskbar(GetAncestor(window, GA_ROOT))) {
        if (object == OBJID_WINDOW || object == OBJID_CLIENT || event == EVENT_OBJECT_REORDER)
            // Never mutate the region vector inside a reentrant WinEvent callback.
            PostMessageW(gApp->hwnd, kNativeEvent, event, reinterpret_cast<LPARAM>(window));
    }
}
LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    auto app = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        app->hwnd = hwnd; SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (!app) return DefWindowProcW(hwnd, message, wp, lp);
    if (message == app->taskbarCreated && message) { app->ResetRetry(); app->trayAdded = false; app->Tray(true); app->Dirty(); return 0; }
    if (message && message == app->shellMessage) {
        // Taskbar UIA providers sometimes omit events for a new or closed app.
        if (app->options.clickThrough && (wp == HSHELL_WINDOWCREATED ||
            wp == HSHELL_WINDOWDESTROYED || wp == HSHELL_WINDOWREPLACED)) {
            app->WindowListChanged();
        }
        return 0;
    }
    if (message == app->quitMessage && message) { DestroyWindow(hwnd); return 0; }
    switch (message) {
    case kDirty: app->scanner->AcknowledgeDirty(); app->LayoutChanged(); return 0;
    case kResults: app->Results(); return 0;
    case kNativeEvent:
        if (wp == EVENT_OBJECT_LOCATIONCHANGE && !StableVisible(reinterpret_cast<HWND>(lp)))
            app->regions.Suspend(reinterpret_cast<HWND>(lp));
        app->Dirty(); return 0;
    case kGuardDead:
        if (app->guard.Healthy()) return 0; // A replacement guard already started.
        app->regions.RestoreAll(); app->options.clickThrough = false;
        KillTimer(hwnd, kScanTimeout); app->scanPending = false;
        app->status = L"Recovery process exited; click-through disabled"; app->Tray(); return 0;
    case WM_TIMER:
        if (wp == kDebounce) app->Refresh();
        else if (wp == kAnimationEnd) {
            if (GetTickCount64() < app->animationUntil) return 0;
            KillTimer(hwnd, kAnimationEnd);
            app->animationUntil = 0;
            if (app->options.clickThrough) app->Dirty();
        }
        else if (wp == kLayoutSettled) {
            KillTimer(hwnd, kLayoutSettled);
            if (app->options.clickThrough) app->Dirty();
        }
        else if (wp == kRetry) { KillTimer(hwnd, kRetry); app->Dirty(); }
        else if (wp == kDiagnosticTimeout) { app->WriteReport({}); DestroyWindow(hwnd); }
        else if (wp == kSmokeTimeout) app->FinishSmoke();
        else if (wp == kXamlRetry) {
            if (!app->retryArmed || GetTickCount64() < app->retryDue) return 0;
            KillTimer(hwnd, kXamlRetry); app->retryArmed = false;
            const auto action = app->NextRetry();
            if (action != RetryAction::stop) {
                if (action == RetryAction::newPass) {
                    ++app->xamlRetries;
                    app->xaml.ResetCandidates();
                }
                app->xamlPid = 0;
                app->Dirty();
            }
        }
        else if (wp == kStaleMask) {
            KillTimer(hwnd, kStaleMask);
            if (app->graceArmed) app->SuspendMasks();
            app->graceArmed = false;
        }
        else if (wp == kScanTimeout) {
            if (!app->scanPending) return 0;
            KillTimer(hwnd, kScanTimeout); app->scanPending = false; app->SuspendMasks();
            ++app->generation; // Results from this timed-out request must never reinstall its old mask.
            if (++app->scanRetries <= 2) app->Dirty();
            app->status = L"Layout query timed out; click-through paused"; app->Tray();
        }
        return 0;
    case kTray:
        if (LOWORD(lp) == WM_CONTEXTMENU || LOWORD(lp) == NIN_SELECT || LOWORD(lp) == NIN_KEYSELECT)
            app->Menu({GET_X_LPARAM(wp), GET_Y_LPARAM(wp)});
        return 0;
    case WM_DISPLAYCHANGE: case WM_SETTINGCHANGE: case WM_DPICHANGED:
        app->regions.RestoreAll(); app->Dirty(); return 0;
    case WM_QUERYENDSESSION: return TRUE;
    case WM_ENDSESSION: if (wp) { app->Shutdown(); PostQuitMessage(0); } return 0;
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    case WM_DESTROY: app->Shutdown(); PostQuitMessage(0); return 0;
    default:
        if (message == WM_APP + 41) {
            app->ScheduleXamlRetry(); app->Tray(); // XAML status must not overwrite the independent click-through status.
            return 0;
        }
        return DefWindowProcW(hwnd, message, wp, lp);
    }
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int argc{}; LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 2;
    if (argc == 4 && wcscmp(argv[1], L"--guard") == 0) {
        int result = RunGuard(argv[2], wcstoul(argv[3], nullptr, 10)); LocalFree(argv); return result;
    }
    const UINT quitMessage = RegisterWindowMessageW(L"ClearTaskbar.Exit.1");
    if (argc == 2 && wcscmp(argv[1], L"--exit") == 0) {
        HWND existing = FindWindowW(kWindowClass, nullptr);
        if (existing) PostMessageW(existing, quitMessage, 0, 0);
        LocalFree(argv); return existing ? 0 : 1;
    }
    App app; app.quitMessage = quitMessage;
    if (argc == 3 && wcscmp(argv[1], L"--diagnose") == 0) { app.diagnostic = true; app.diagnosticPath = argv[2]; }
    if (argc == 3 && wcscmp(argv[1], L"--smoke-test") == 0) { app.smokeTest = true; app.diagnosticPath = argv[2]; }
    LocalFree(argv);
    HANDLE singleton = nullptr;
    if (!app.diagnostic) {
        singleton = CreateMutexW(nullptr, FALSE, L"Local\\ClearTaskbar.Instance.1");
        if (!singleton || GetLastError() == ERROR_ALREADY_EXISTS) { if (singleton) CloseHandle(singleton); return 0; }
    }
    auto ini = IniPath();
    app.options.transparency = GetPrivateProfileIntW(L"ClearTaskbar", L"Transparency", 1, ini.c_str()) != 0;
    app.options.clickThrough = GetPrivateProfileIntW(L"ClearTaskbar", L"ClickThrough", 1, ini.c_str()) != 0;
    app.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSEXW cls{sizeof(cls)}; cls.hInstance = instance; cls.lpfnWndProc = WindowProc;
    cls.lpszClassName = app.diagnostic ? kDiagnosticClass : kWindowClass;
    RegisterClassExW(&cls);
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, cls.lpszClassName, L"ClearTaskbar", WS_POPUP,
        0, 0, 0, 0, nullptr, nullptr, instance, &app);
    if (!window) { if (singleton) CloseHandle(singleton); return 2; }
    if (!app.diagnostic && RegisterShellHookWindow(window))
        app.shellMessage = RegisterWindowMessageW(L"SHELLHOOK");
    gApp = &app; app.icon = MakeIcon(); app.Tray(true);
    app.scanner = std::make_unique<UiaScanner>(window, kDirty, kResults);
    if (app.diagnostic) SetTimer(window, kDiagnosticTimeout, 10000, nullptr);
    if (app.smokeTest) SetTimer(window, kSmokeTimeout, 15000, nullptr);
    app.Dirty();
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    app.Shutdown(); gApp = nullptr;
    if (singleton) CloseHandle(singleton);
    return 0;
}
