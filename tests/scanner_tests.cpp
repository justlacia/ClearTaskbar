// SPDX-License-Identifier: MIT
// Exercises UIA against our own native mock taskbar; does not touch Explorer.
#include <windows.h>
#include <cstdio>
#include <memory>
#include "uia_scanner.hpp"

namespace {
constexpr UINT dirtyMessage = WM_APP + 10, resultMessage = WM_APP + 11;
int stage{}, failures{}, dirtyEvents{};
std::unique_ptr<cleartaskbar::UiaScanner> scanner;
HWND first{}, second{};

void Check(bool condition, const char* description) {
    std::printf("%s %s\n", condition ? "PASS" : "FAIL", description);
    if (!condition) ++failures;
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == dirtyMessage) { ++dirtyEvents; return 0; }
    if (message == resultMessage) {
        std::uint64_t generation = UINT64_MAX;
        const auto results = scanner->TakeResults(&generation);
        if (generation == UINT64_MAX) return 0; // Coalesced notification already consumed.
        if (stage == 4) {
            Check(generation == 9 && results.empty(), "empty cancellation batch retains its generation");
            std::uint64_t duplicate{};
            Check(scanner->TakeResults(&duplicate).empty() && duplicate == UINT64_MAX,
                "duplicate result notification cannot be mistaken for a new empty batch");
            PostQuitMessage(0); return 0;
        }
        for (const auto& layout : results) {
            std::wprintf(L"stage=%d valid=%d generation=%llu controls=%zu error=%ls\n",
                stage, layout.valid, layout.generation, layout.controls.size(), layout.error.c_str());
            if (stage == 0) {
                Check(layout.valid && layout.generation == 5 && layout.controls.size() == 1,
                    "latest request returns one native button");
                RECT expected{};
                GetWindowRect(first, &expected);
                Check(layout.controls.size() == 1 && EqualRect(&layout.controls[0], &expected),
                    "control bounds are physical screen coordinates");
                second = CreateWindowExW(0, L"BUTTON", L"Second", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                    250, 10, 100, 40, window, nullptr, GetModuleHandleW(nullptr), nullptr);
                stage = 1;
                scanner->Request({window}, 6);
            } else if (stage == 1) {
                Check(layout.valid && layout.generation == 6 && layout.controls.size() == 2,
                    "dynamic addition is measured in a fresh generation");
                stage = 2;
                scanner->Request({reinterpret_cast<HWND>(1)}, 7);
            } else if (stage == 2) {
                Check(!layout.valid && layout.generation == 7 && !layout.error.empty(),
                    "unavailable HWND fails open with an explanation");
                DestroyWindow(second);
                SetWindowPos(first, nullptr, 10, 10, 900, 40, SWP_NOZORDER | SWP_NOACTIVATE);
                stage = 3;
                scanner->Request({window}, 8);
            } else {
                Check(!layout.valid && layout.generation == 8,
                    "ambiguous full-width actionable geometry is rejected");
                stage = 4;
                scanner->Request({}, 9);
            }
        }
        return 0;
    }
    if (message == WM_TIMER) {
        Check(false, "UIA result arrived within 15 seconds");
        PostQuitMessage(1);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}
}

int wmain() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc{};
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"Shell_TrayWnd";
    if (!RegisterClassW(&wc)) return 10;
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName,
        L"ClearTaskbar isolated scanner test", WS_POPUP | WS_VISIBLE,
        100, 100, 1000, 60, nullptr, nullptr, wc.hInstance, nullptr);
    if (!window) return 11;
    first = CreateWindowExW(0, L"BUTTON", L"First", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        100, 10, 100, 40, window, nullptr, wc.hInstance, nullptr);
    scanner = std::make_unique<cleartaskbar::UiaScanner>(window, dirtyMessage, resultMessage);
    scanner->Request({window}, 4);
    scanner->Request({window}, 5);
    SetTimer(window, 1, 15000, nullptr);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    scanner.reset();
    DestroyWindow(window);
    std::printf("Failures=%d; observed dirty events=%d (provider-dependent).\n", failures, dirtyEvents);
    return failures;
}
