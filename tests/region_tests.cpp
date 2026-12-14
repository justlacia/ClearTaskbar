// SPDX-License-Identifier: MIT
// No synthetic input is sent. Native integration checks WindowFromPoint against
// two windows that belong to these test processes, never the real taskbar.
#include <windows.h>
#include <objbase.h>
#include <cstdio>
#include <cwchar>
#include <string>
#include "regions.hpp"

using namespace cleartaskbar;
namespace {
int failures{};
void Check(bool condition, const char* description) {
    std::printf("%s %s\n", condition ? "PASS" : "FAIL", description);
    if (!condition) ++failures;
}
LRESULT CALLBACK TestProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(window, message, wparam, lparam);
}
struct ChildData { RECT bounds; UINT64 window; DWORD pid; };

int Child(const wchar_t* base) {
    HANDLE mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, base);
    HANDLE ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, (std::wstring(base) + L".ready").c_str());
    HANDLE stop = OpenEventW(SYNCHRONIZE, FALSE, (std::wstring(base) + L".stop").c_str());
    auto data = mapping ? static_cast<ChildData*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ChildData))) : nullptr;
    if (!data || !ready || !stop) return 20;
    WNDCLASSW wc{};
    wc.lpfnWndProc = TestProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"Shell_TrayWnd";
    if (!RegisterClassW(&wc)) return 21;
    const auto r = data->bounds;
    HWND window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"ClearTaskbar test-owned target", WS_POPUP | WS_VISIBLE,
        r.left, r.top, r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
    if (!window) return 22;
    SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    data->window = reinterpret_cast<UINT64>(window);
    data->pid = GetCurrentProcessId();
    SetEvent(ready);
    bool running = true;
    while (running) {
        const DWORD wait = MsgWaitForMultipleObjects(1, &stop, FALSE, INFINITE, QS_ALLINPUT);
        if (wait == WAIT_OBJECT_0 || wait == WAIT_FAILED) break;
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) { running = false; break; }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    DestroyWindow(window);
    UnmapViewOfFile(data);
    CloseHandle(stop); CloseHandle(ready); CloseHandle(mapping);
    return 0;
}

void Geometry() {
    const RECT bar{-1920, 1020, 0, 1080};
    const std::vector<RECT> controls{{-1000, 1028, -940, 1078}, {-900, 1028, -840, 1078}, {-180, 1020, 0, 1080}};
    auto region = BuildRegion(bar, controls, false);
    Check(static_cast<bool>(region), "physical geometry on a negative-coordinate monitor");
    Check(region && PtInRegion(region.get(), 930, 20), "first icon is retained");
    Check(region && PtInRegion(region.get(), 1030, 20), "second disjoint icon is retained");
    Check(region && !PtInRegion(region.get(), 990, 20), "gap between icon rectangles is a real region hole");
    Check(region && !PtInRegion(region.get(), 30, 20), "blank left area is outside the window region");
    Check(region && PtInRegion(region.get(), 1900, 20), "system tray rectangle is retained");
    Check(region && !PtInRegion(region.get(), 930, 7), "padding above a control is not guessed clickable");

    const RECT scaled{2560, -72, 6400, 0};
    auto dpi = BuildRegion(scaled, {{4000, -60, 4072, -4}}, false);
    Check(dpi && PtInRegion(dpi.get(), 1441, 13) && !PtInRegion(dpi.get(), 1439, 13),
        "150-percent physical pixels are not scaled a second time");
    auto clipped = BuildRegion(RECT{100, 100, 500, 160}, {{50, 80, 150, 130}}, false);
    Check(clipped && PtInRegion(clipped.get(), 0, 0) && PtInRegion(clipped.get(), 49, 29) && !PtInRegion(clipped.get(), 50, 29),
        "controls are clipped to the taskbar rectangle with exclusive right/bottom edges");
    auto rtl = BuildRegion(RECT{100, 100, 500, 160}, {{150, 110, 200, 150}}, false, true);
    Check(rtl && PtInRegion(rtl.get(), 325, 20) && !PtInRegion(rtl.get(), 75, 20),
        "RTL window coordinates mirror the control region");
    auto edge = BuildRegion(bar, controls, true);
    Check(edge && PtInRegion(edge.get(), 20, 59) && !PtInRegion(edge.get(), 20, 57),
        "native auto-hide retains a two-physical-pixel bottom activation strip");
    Check(edge && PtInRegion(edge.get(), 20, 0) && PtInRegion(edge.get(), 20, 1) && !PtInRegion(edge.get(), 20, 2),
        "hidden taskbar keeps its top wake-up edge before the move callback arrives");
    Check(region && !PtInRegion(region.get(), 20, 59), "no extra edge is retained when auto-hide is disabled");
    auto copied = CopyRegion(region.get());
    Check(copied && EqualRgn(copied.get(), region.get()), "region snapshots are exact independent copies");
    Check(!BuildRegion(bar, {}, false), "empty control sets are rejected");
    Check(!BuildRegion(bar, {{1, 1, 20, 20}}, false), "wholly off-taskbar controls are rejected");
    Check(!BuildRegion(RECT{0, 0, 0, 60}, controls, false), "zero-width geometry is rejected");
    Check(!BuildRegion(RECT{0, 0, 50000, 60}, controls, false), "unsupported huge geometry is rejected");
}

int AbruptHost(HWND target, DWORD pid, bool pending) {
    RegionGuard guard;
    if (!guard.Start()) return 31;
    Regions regions(guard);
    RECT bounds{}; GetWindowRect(target, &bounds);
    if (!regions.Apply(target, pid, bounds, {{150, 160, 200, 200}}, false)) return 32;
    if (pending) {
        Region before(CreateRectRgn(0, 0, 0, 0));
        auto after = BuildRegion(bounds, {{250, 160, 300, 200}}, false);
        DWORD actualPid{}; const DWORD tid = GetWindowThreadProcessId(target, &actualPid);
        if (!before || !after || GetWindowRgn(target, before.get()) == ERROR ||
            !guard.Remember(target, pid, tid, nullptr, before.get(), after.get())) return 33;
        // Deliberately leave the published new snapshot ahead of SetWindowRgn.
    }
    ExitProcess(0); // Deliberately bypass all C++ destructors, exercising owner-death recovery.
}

void CheckAbruptRecovery(HWND target, DWORD pid, const wchar_t* exe, bool pending) {
    std::wstring command = L"\"" + std::wstring(exe) + L"\" --abrupt-host " +
        std::to_wstring(reinterpret_cast<UINT64>(target)) + L" " + std::to_wstring(pid) +
        (pending ? L" 1" : L" 0");
    STARTUPINFOW startup{sizeof(startup)}; PROCESS_INFORMATION child{};
    if (!CreateProcessW(exe, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &startup, &child)) { Check(false, "launch abrupt-exit test host"); return; }
    CloseHandle(child.hThread);
    const bool exited = WaitForSingleObject(child.hProcess, 8000) == WAIT_OBJECT_0;
    DWORD code = 99; GetExitCodeProcess(child.hProcess, &code);
    Check(exited && code == 0, "test host applies region and exits without destructors");
    if (!exited) TerminateProcess(child.hProcess, 99); // Only our own test host.
    CloseHandle(child.hProcess);
    bool restored = false;
    for (unsigned attempt = 0; attempt < 200 && !restored; ++attempt) {
        Region region(CreateRectRgn(0, 0, 0, 0));
        restored = region && GetWindowRgn(target, region.get()) == ERROR;
        if (!restored) Sleep(10); // Bounded test assertion; production has no polling loop.
    }
    Check(restored, pending ? "guardian recovers crash between snapshot publication and region change" :
        "guardian restores region after abrupt owner death");
}

void NativeWindows() {
    WNDCLASSW wc{};
    wc.lpfnWndProc = TestProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"ClearTaskbar.Test.Behind";
    Check(RegisterClassW(&wc) != 0, "register test-owned underlying window");
    const RECT bounds{100, 150, 500, 210};
    HWND behind = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"ClearTaskbar test-owned underlying window", WS_POPUP | WS_VISIBLE,
        bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
        nullptr, nullptr, wc.hInstance, nullptr);
    Check(behind != nullptr, "create test-owned underlying window");
    GUID guid{}; CoCreateGuid(&guid);
    wchar_t guidText[40]{}; StringFromGUID2(guid, guidText, 40);
    const std::wstring base = L"Local\\ClearTaskbar.Test." + std::wstring(guidText);
    HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(ChildData), base.c_str());
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, (base + L".ready").c_str());
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, (base + L".stop").c_str());
    auto data = mapping ? static_cast<ChildData*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ChildData))) : nullptr;
    if (!data || !ready || !stop || !behind) { Check(false, "initialize isolated native test"); return; }
    *data = ChildData{bounds, 0, 0};
    wchar_t path[32768]{}; GetModuleFileNameW(nullptr, path, 32768);
    std::wstring command = L"\"" + std::wstring(path) + L"\" --region-child \"" + base + L"\"";
    STARTUPINFOW startup{sizeof(startup)}; PROCESS_INFORMATION process{};
    const bool launched = CreateProcessW(path, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
        nullptr, nullptr, &startup, &process) != FALSE;
    Check(launched, "launch separate test-owned target process");
    if (launched) {
        CloseHandle(process.hThread);
        HANDLE waits[]{ready, process.hProcess};
        const bool initialized = WaitForMultipleObjects(2, waits, FALSE, 7000) == WAIT_OBJECT_0;
        Check(initialized, "target process publishes its window");
        if (initialized) {
            const HWND target = reinterpret_cast<HWND>(data->window);
            const POINT hole{120, 175}, icon{165, 175};
            Check(data->pid != GetCurrentProcessId(), "target and underlying window have different processes");
            Check(WindowFromPoint(hole) == target, "unmodified top window receives hit testing");
            RegionGuard guard;
            Check(guard.Start(), "recovery process starts for isolated native test");
            {
                Regions regions(guard);
                const std::vector<RECT> controls{{150, 160, 200, 200}, {350, 160, 400, 200}};
                const bool applied = regions.Apply(target, data->pid, bounds, controls, false);
                Check(applied, "SetWindowRgn accepts the cross-process taskbar window");
                if (applied) {
                    Check(WindowFromPoint(hole) == behind,
                        "native WindowFromPoint resolves a region hole to the underlying process");
                    Check(WindowFromPoint(icon) == target,
                        "native WindowFromPoint retains the target control island");
                    auto prior = BuildRegion(bounds, controls, false);
                    regions.Suspend(target);
                    Check(!regions.Contains(target) && regions.Count() == 0, "hidden mask is inactive");
                    Check(WindowFromPoint(hole) == target, "suspension restores normal hit testing");
                    Check(SetWindowRgn(target, prior.get(), TRUE) != 0, "simulate Explorer replaying prior mask");
                    prior.release();
                    const std::vector<RECT> wider{{105, 160, 220, 200}, {320, 160, 450, 200}};
                    Check(regions.Apply(target, data->pid, bounds, wider, false) &&
                        WindowFromPoint(hole) == target, "replayed mask expands to include newly exposed buttons");
                    auto other = Region(CreateRectRgn(0, 0, 17, 17));
                    if (SetWindowRgn(target, other.get(), TRUE)) other.release();
                    Check(!regions.Apply(target, data->pid, bounds, controls, false),
                          "unrecognized masks remain under external ownership");
                    RECT external{};
                    Check(GetWindowRgnBox(target, &external) == SIMPLEREGION && external.right == 17,
                          "external region is preserved");
                    auto replay = BuildRegion(bounds, controls, false);
                    if (SetWindowRgn(target, replay.get(), TRUE)) replay.release();
                    regions.Restore(target);
                    Check(WindowFromPoint(hole) == target, "restoring the original region restores original hit testing");
                    Region restored(CreateRectRgn(0, 0, 0, 0));
                    Check(GetWindowRgn(target, restored.get()) == ERROR, "original absence of an explicit region is restored");
                }
            }
            guard.Stop();
            CheckAbruptRecovery(target, data->pid, path, false);
            CheckAbruptRecovery(target, data->pid, path, true);
        }
        SetEvent(stop);
        if (WaitForSingleObject(process.hProcess, 3000) != WAIT_OBJECT_0) {
            Check(false, "test target exits promptly");
            TerminateProcess(process.hProcess, 99); // Only the child created above.
        }
        CloseHandle(process.hProcess);
    }
    UnmapViewOfFile(data); CloseHandle(stop); CloseHandle(ready); CloseHandle(mapping);
    DestroyWindow(behind);
}
}

int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc == 3 && !std::wcscmp(argv[1], L"--region-child")) return Child(argv[2]);
    if (argc == 4 && !std::wcscmp(argv[1], L"--guard")) return RunGuard(argv[2], std::wcstoul(argv[3], nullptr, 10));
    if (argc == 5 && !std::wcscmp(argv[1], L"--abrupt-host"))
        return AbruptHost(reinterpret_cast<HWND>(std::wcstoull(argv[2], nullptr, 10)),
            std::wcstoul(argv[3], nullptr, 10), std::wcstoul(argv[4], nullptr, 10) != 0);
    Geometry();
    NativeWindows();
    std::printf("Failures=%d. WindowFromPoint validates native hit targeting, not physical mouse delivery.\n", failures);
    return failures;
}
