# ClearTaskbar

**English** · [Türkçe](README.tr.md)

I made ClearTaskbar for people who auto-hide the Windows 11 taskbar on an OLED display, and for anyone who likes a transparent taskbar. Even a fully transparent taskbar can catch a click meant for the window underneath. If Discord’s mute button sits behind an empty stretch of taskbar, for example, ClearTaskbar lets Windows target the underlying window while keeping taskbar buttons, the clock and the notification area clickable.

[Download ClearTaskbar for Windows](https://github.com/justlacia/ClearTaskbar/releases/latest)

## Getting started

Exit the old copy before upgrading. In v2 (build 2.0.1), reopening ClearTaskbar reuses the compatible XAML helper in Explorer. If an older, incompatible helper is still loaded, the first upgrade may require a new Windows session or a restart of Windows Explorer. The tray tooltip reports this condition.

1. Download `ClearTaskbar.exe`, keep it in a permanent writable folder (such as your Documents folder), and run it as your normal Windows user.
2. Right-click the ClearTaskbar tray icon (also check hidden icons). Use **Enable transparency** and **Enable click-through** independently. The tooltip reports pending or unavailable features.
3. Select **Start with Windows** to launch at sign-in. **Restore defaults** turns both features and startup off. **Exit** restores the taskbar for the current session. Preferences are saved next to the EXE.

## What happens to clicks?

ClearTaskbar reads control bounds through UI Automation and uses a Win32 window region to exclude the empty space from hit testing. Windows delivers clicks to the window underneath. If control bounds are uncertain, ClearTaskbar restores the normal input area. Background transparency uses XAML Diagnostics inside Explorer. The taskbar element names can change with Windows updates.

When apps open or close, ClearTaskbar briefly expands the area beside moving icons before measuring again. Clicks in that narrow margin may reach the taskbar during the transition. Windows keeps control of auto-hide. ClearTaskbar preserves narrow activation strips and the native notification area, including gaps inside it. The app under the taskbar must actually occupy that space. A maximized window that ends above the taskbar has nothing there to click.

## Test coverage and limits

The build passed tests for cross-process window targeting, UI Automation control changes and XAML retry behavior. A Windows 11 smoke test recorded background changes and restoration. Live tests covered opening and closing a test window, Start and auto-hide. Physical clicks in Discord, reliable recovery after Explorer restarts and mixed-DPI multi-monitor use still need verification. Earlier measurements put the main process working set at 19–26 MiB. See the [test notes](docs/TESTING.md) for configurations and limits.

## Building

Run `build.bat` with Visual Studio 2022 C++ Build Tools, an AMD64 MSVC toolchain, the Windows SDK (tested with 26100) and CMake 3.24 or later. The script runs CTest and writes `dist/ClearTaskbar.exe`. The portable executable embeds the XAML helper and extracts it at runtime. On exit, ClearTaskbar restores the background and removes its UI callbacks. The helper stays in Explorer with an idle thread waiting on a Windows event for the next launch.

Native C++20 and Win32. [MIT license](LICENSE).
