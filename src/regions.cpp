#include "regions.hpp"
#include <algorithm>
#include <limits>

namespace cleartaskbar {
bool SameRect(const RECT& a, const RECT& b) noexcept {
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}
Region CopyRegion(HRGN source) {
    if (!source) return {};
    Region result(CreateRectRgn(0, 0, 0, 0));
    if (!result || CombineRgn(result.get(), source, nullptr, RGN_COPY) == ERROR) return {};
    return result;
}
Region BuildRegion(const RECT& w, const std::vector<RECT>& controls, bool autoHide, bool rtl) {
    const auto width = static_cast<long long>(w.right) - w.left;
    const auto height = static_cast<long long>(w.bottom) - w.top;
    if (width <= 0 || height <= 0 || width > 32767 || height > 32767 || controls.empty()) return {};
    Region region(CreateRectRgn(0, 0, 0, 0));
    if (!region) return {};
    size_t included = 0;
    for (const auto& control : controls) {
        RECT r{};
        if (!IntersectRect(&r, &w, &control)) continue;
        r.left -= w.left; r.right -= w.left;
        r.top -= w.top; r.bottom -= w.top;
        if (rtl) {
            auto left = r.left;
            r.left = static_cast<LONG>(width) - r.right;
            r.right = static_cast<LONG>(width) - left;
        }
        Region part(CreateRectRgnIndirect(&r));
        if (!part || CombineRgn(region.get(), region.get(), part.get(), RGN_OR) == ERROR) return {};
        ++included;
    }
    if (!included) return {};
    if (autoHide) {
        Region edge(CreateRectRgn(0, std::max(0L, static_cast<LONG>(height) - 2),
                                  static_cast<LONG>(width), static_cast<LONG>(height)));
        if (!edge || CombineRgn(region.get(), region.get(), edge.get(), RGN_OR) == ERROR) return {};
        // When Explorer slides the HWND below the screen, the exposed wake-up
        // edge is the TOP of the window. Keep it even before the move event arrives.
        Region reveal(CreateRectRgn(0, 0, static_cast<LONG>(width), std::min(2L, static_cast<LONG>(height))));
        if (!reveal || CombineRgn(region.get(), region.get(), reveal.get(), RGN_OR) == ERROR) return {};
    }
    return region;
}

static bool IsTaskbar(HWND hwnd) {
    wchar_t name[64]{};
    return GetClassNameW(hwnd, name, 64) &&
        (lstrcmpW(name, L"Shell_TrayWnd") == 0 || lstrcmpW(name, L"Shell_SecondaryTrayWnd") == 0);
}
static bool Identity(HWND hwnd, DWORD pid, DWORD tid) {
    DWORD current{};
    return IsTaskbar(hwnd) && GetWindowThreadProcessId(hwnd, &current) == tid && current == pid;
}
bool Regions::State::Matches(HRGN region) const {
    if (!region) return false;
    if (applied && EqualRgn(region, applied.get())) return true;
    for (const auto& prior : previous)
        if (prior && EqualRgn(region, prior.get())) return true;
    return false;
}
void Regions::State::Record(Region next) {
    suspended = false;
    if (applied && EqualRgn(applied.get(), next.get())) return;
    for (size_t i = previous.size() - 1; i > 0; --i)
        previous[i] = std::move(previous[i - 1]);
    previous[0] = std::move(applied);
    applied = std::move(next);
}
Regions::~Regions() { RestoreAll(); }
bool Regions::Apply(HWND hwnd, DWORD pid, const RECT& measured,
                    const std::vector<RECT>& controls, bool autoHide) {
    error_.clear();
    RECT actual{};
    DWORD actualPid{};
    DWORD tid = GetWindowThreadProcessId(hwnd, &actualPid);
    if (!tid || actualPid != pid || !IsTaskbar(hwnd) ||
        !GetWindowRect(hwnd, &actual) || !SameRect(measured, actual)) {
        Restore(hwnd); return false;
    }
    if (!guard_.Healthy()) { error_ = L"Recovery process unavailable"; RestoreAll(); return false; }
    auto next = BuildRegion(actual, controls, autoHide,
                            (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_LAYOUTRTL) != 0);
    if (!next) { error_ = L"Invalid control geometry"; Restore(hwnd); return false; }
    Region observed(CreateRectRgn(0, 0, 0, 0));
    if (!observed) { Restore(hwnd); return false; }
    int kind = GetWindowRgn(hwnd, observed.get());
    if (kind == ERROR) observed.reset(); // No explicit region, normal for Explorer.
    auto it = std::find_if(states_.begin(), states_.end(), [=](const State& s) { return s.hwnd == hwnd; });
    const auto marker = reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(GetCurrentProcessId()));
    // HWNDs can be recycled on the very same Explorer thread. The GUID property
    // disappears with the original window, unlike its numeric HWND/PID/TID.
    if (it != states_.end() && (!Identity(hwnd, it->pid, it->tid) ||
        GetPropW(hwnd, guard_.PropertyName().c_str()) != marker)) {
        guard_.Forget(hwnd); states_.erase(it); return false;
    }
    if (it != states_.end() && !it->suspended && observed && EqualRgn(observed.get(), next.get()) &&
        EqualRgn(observed.get(), it->applied.get())) return true;
    Region full(CreateRectRgn(0, 0, actual.right - actual.left, actual.bottom - actual.top));
    if (!full) { Restore(hwnd); return false; }
    const bool own = it != states_.end() && it->Matches(observed.get());
    // Explorer can use a nonrectangular region during tablet/auto-hide transitions.
    // Preserve it. A different customization tool's region is likewise not ours.
    if (observed && !own && !EqualRgn(observed.get(), full.get())) {
        if (it != states_.end()) it->suspended = true;
        error_ = L"Explorer owns a transitional or custom region";
        return false;
    }
    bool inserted = false;
    if (it == states_.end()) {
        State s{}; s.hwnd = hwnd; s.pid = pid; s.tid = tid;
        // Only no-region and full-window regions reach this point. Normalize
        // both to no explicit region: restoring an old full-size rectangle
        // after a DPI/display resize could otherwise clip the new taskbar.
        states_.push_back(std::move(s)); it = std::prev(states_.end()); inserted = true;
    }
    auto duplicate = CopyRegion(next.get());
    if (!duplicate || !guard_.Remember(hwnd, pid, tid, it->original.get(), observed.get(), next.get())) {
        error_ = L"Could not save recovery snapshot";
        if (inserted) states_.erase(it);
        else Restore(hwnd);
        return false;
    }
    if (!SetPropW(hwnd, guard_.PropertyName().c_str(), marker)) {
        error_ = L"Cannot mark taskbar ownership";
        if (inserted) { guard_.Forget(hwnd); states_.erase(it); }
        else Restore(hwnd);
        return false;
    }
    RECT latest{};
    if (!Identity(hwnd, pid, tid) || GetPropW(hwnd, guard_.PropertyName().c_str()) != marker ||
        !GetWindowRect(hwnd, &latest) || !SameRect(actual, latest)) {
        Restore(hwnd); return false;
    }
    if (!SetWindowRgn(hwnd, next.get(), TRUE)) {
        error_ = L"SetWindowRgn failed";
        if (inserted) { RemovePropW(hwnd, guard_.PropertyName().c_str()); guard_.Forget(hwnd); states_.erase(it); }
        else Restore(hwnd);
        return false;
    }
    next.release(); // USER owns the region after a successful SetWindowRgn.
    it->Record(std::move(duplicate));
    return true;
}
void Regions::Suspend(HWND hwnd) { RestoreWindow(hwnd, true); }
void Regions::Restore(HWND hwnd) { RestoreWindow(hwnd, false); }
void Regions::RestoreWindow(HWND hwnd, bool suspend) {
    auto it = std::find_if(states_.begin(), states_.end(), [=](const State& s) { return s.hwnd == hwnd; });
    if (it == states_.end()) return;
    const auto marker = reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(GetCurrentProcessId()));
    if (Identity(hwnd, it->pid, it->tid) && GetPropW(hwnd, guard_.PropertyName().c_str()) == marker) {
        Region current(CreateRectRgn(0, 0, 0, 0));
        if (!current) { error_ = L"Could not allocate restore region"; return; }
        // Do not undo a change made by Explorer or another tool after ours.
        if (GetWindowRgn(hwnd, current.get()) != ERROR && it->Matches(current.get())) {
            auto original = CopyRegion(it->original.get());
            if (it->original && !original) { error_ = L"Could not copy restore region"; return; }
            if (!SetWindowRgn(hwnd, original.get(), TRUE)) { error_ = L"Could not restore taskbar region"; return; }
            original.release();
        }
        // Keep the HWND identity and recovery snapshot while hidden. A recycled
        // handle loses the GUID marker and cannot inherit the cached shapes.
        if (suspend) {
            it->suspended = true;
            return;
        }
        RemovePropW(hwnd, guard_.PropertyName().c_str());
    }
    guard_.Forget(hwnd); states_.erase(it);
}
void Regions::RestoreAll() {
    std::vector<HWND> windows;
    for (auto& s : states_) windows.push_back(s.hwnd);
    for (auto hwnd : windows) Restore(hwnd);
}
void Regions::Retain(const std::vector<HWND>& windows) {
    std::vector<HWND> gone;
    for (auto& s : states_)
        if (std::find(windows.begin(), windows.end(), s.hwnd) == windows.end()) gone.push_back(s.hwnd);
    for (auto hwnd : gone) Restore(hwnd);
}
}
