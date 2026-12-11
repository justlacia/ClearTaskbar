// SPDX-License-Identifier: MIT
// Read-only probe: never calls SetWindowRgn, changes Explorer properties or loads
// the XAML payload. Run on the interactive desktop to inspect the real provider.
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <sstream>
#include <string>
#include <vector>
#include "uia_scanner.hpp"

namespace {
constexpr UINT dirtyMessage = WM_APP + 20, resultMessage = WM_APP + 21;
constexpr UINT_PTR timeoutTimer = 1;
std::unique_ptr<cleartaskbar::UiaScanner> scanner;
HWND reportControl{}, closeButton{};
std::wstring reportPath;
std::wostringstream report;
bool completed{};

void WriteReport(HWND window, const wchar_t* status) {
    const std::wstring content = report.str();
    FILE* output{};
    const errno_t error = _wfopen_s(&output, reportPath.c_str(), L"wt, ccs=UTF-8");
    if (!error && output) { std::fputws(content.c_str(), output); std::fclose(output); }
    std::wstring displayed = std::wstring(status) + L"\r\nReport: " + reportPath + L"\r\n\r\n" + content;
    if (error) displayed = L"Report file could not be written.\r\n" + displayed;
    SetWindowTextW(reportControl, displayed.c_str());
    SetWindowTextW(window, completed ? L"ClearTaskbar Desktop Probe - complete" : L"ClearTaskbar Desktop Probe");
}

BOOL CALLBACK EnumerateTaskbars(HWND window, LPARAM parameter) {
    wchar_t name[96]{};
    if (GetClassNameW(window, name, 96) &&
        (!std::wcscmp(name, L"Shell_TrayWnd") || !std::wcscmp(name, L"Shell_SecondaryTrayWnd")))
        reinterpret_cast<std::vector<HWND>*>(parameter)->push_back(window);
    return TRUE;
}

void DescribeTaskbar(HWND window) {
    DWORD pid{}; GetWindowThreadProcessId(window, &pid);
    wchar_t className[96]{}; GetClassNameW(window, className, 96);
    RECT bounds{}; GetWindowRect(window, &bounds);
    report << L"Taskbar HWND=" << window << L" PID=" << pid << L" class=" << className
        << L" visible=" << IsWindowVisible(window) << L" DPI=" << GetDpiForWindow(window)
        << L" rect=" << bounds.left << L"," << bounds.top << L"," << bounds.right << L"," << bounds.bottom << L"\n";
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process) {
        wchar_t image[32768]{}; DWORD size = 32768;
        if (QueryFullProcessImageNameW(process, 0, image, &size)) report << L"Process image=" << image << L"\n";
        CloseHandle(process);
    }
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_CREATE) {
        reportControl = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"Reading taskbar layout...",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
            12, 12, 720, 400, window, nullptr, GetModuleHandleW(nullptr), nullptr);
        closeButton = CreateWindowExW(0, L"BUTTON", L"Close", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
            640, 425, 92, 30, window, reinterpret_cast<HMENU>(1), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(reportControl, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        SendMessageW(closeButton, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        wchar_t path[32768]{}; GetModuleFileNameW(nullptr, path, 32768);
        reportPath = path;
        reportPath.resize(reportPath.find_last_of(L"\\/") + 1);
        reportPath += L"desktop-probe.txt";
        SYSTEMTIME time{}; GetLocalTime(&time);
        report << L"ClearTaskbar read-only desktop probe\n"
               << L"Local timestamp=" << time.wYear << L"-" << time.wMonth << L"-" << time.wDay
               << L" " << time.wHour << L":" << time.wMinute << L":" << time.wSecond << L"\n"
               << L"Process PID=" << GetCurrentProcessId() << L"; all rectangles are physical screen pixels\n";
        std::vector<HWND> taskbars;
        EnumWindows(EnumerateTaskbars, reinterpret_cast<LPARAM>(&taskbars));
        report << L"Taskbar count=" << taskbars.size() << L"\n";
        for (HWND taskbar : taskbars) DescribeTaskbar(taskbar);
        if (taskbars.empty()) {
            report << L"No Explorer taskbar visible to this process. This is not a successful compatibility test.\n";
            completed = true;
            WriteReport(window, L"No taskbar accessible.");
        } else {
            scanner = std::make_unique<cleartaskbar::UiaScanner>(window, dirtyMessage, resultMessage);
            scanner->Request(std::move(taskbars), 1);
            SetTimer(window, timeoutTimer, 15000, nullptr);
            WriteReport(window, L"Reading UI Automation...");
        }
        return 0;
    }
    if (message == dirtyMessage) return 0; // One-shot measurement only.
    if (message == resultMessage && scanner && !completed) {
        for (const auto& layout : scanner->TakeResults()) {
            report << L"\nLayout HWND=" << layout.taskbar << L" PID=" << layout.processId
                << L" valid=" << layout.valid << L" generation=" << layout.generation
                << L" control islands=" << layout.controls.size() << L"\n";
            report << L"Measured window=" << layout.windowRect.left << L"," << layout.windowRect.top
                << L"," << layout.windowRect.right << L"," << layout.windowRect.bottom << L"\n";
            if (!layout.error.empty()) report << L"Error=" << layout.error << L"\n";
            for (const auto& r : layout.controls)
                report << L"Control=" << r.left << L"," << r.top << L"," << r.right << L"," << r.bottom << L"\n";
        }
        report << L"\nNo taskbar settings, regions, backgrounds or input were modified.\n"
            << L"This report verifies only accessible layout, not click delivery, auto-hide or transparency.\n";
        completed = true;
        KillTimer(window, timeoutTimer);
        scanner.reset();
        WriteReport(window, L"Read-only scan complete.");
        return 0;
    }
    if (message == WM_TIMER && !completed) {
        completed = true;
        KillTimer(window, timeoutTimer);
        report << L"UI Automation did not complete within 15 seconds.\n";
        scanner.reset();
        WriteReport(window, L"Scan timed out.");
        return 0;
    }
    if (message == WM_SIZE) {
        const int width = LOWORD(lparam), height = HIWORD(lparam);
        MoveWindow(reportControl, 12, 12, (std::max)(100, width - 24), (std::max)(80, height - 62), TRUE);
        MoveWindow(closeButton, (std::max)(12, width - 104), (std::max)(100, height - 40), 92, 28, TRUE);
        return 0;
    }
    if (message == WM_COMMAND && LOWORD(wparam) == 1) { DestroyWindow(window); return 0; }
    if (message == WM_DESTROY) { scanner.reset(); PostQuitMessage(0); return 0; }
    return DefWindowProcW(window, message, wparam, lparam);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc{};
    wc.lpfnWndProc = WindowProc; wc.hInstance = instance; wc.lpszClassName = L"ClearTaskbar.DesktopProbe";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    if (!RegisterClassW(&wc)) return 1;
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"ClearTaskbar Desktop Probe",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 800, 520, nullptr, nullptr, instance, nullptr);
    if (!window) return 2;
    ShowWindow(window, show);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
