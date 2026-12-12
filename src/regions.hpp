#pragma once
#include <windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace cleartaskbar {
struct RegionDelete { void operator()(HRGN r) const noexcept { if (r) DeleteObject(r); } };
using Region = std::unique_ptr<std::remove_pointer_t<HRGN>, RegionDelete>;
Region CopyRegion(HRGN source);
// Input: physical screen rectangles. Output: window-relative physical pixels.
// 2px top/bottom activation edges are retained only with native auto-hide.
Region BuildRegion(const RECT& window, const std::vector<RECT>& controls,
                   bool autoHide, bool rtl = false);
bool SameRect(const RECT& a, const RECT& b) noexcept;

class RegionGuard {
public:
    RegionGuard();
    ~RegionGuard();
    RegionGuard(const RegionGuard&) = delete;
    RegionGuard& operator=(const RegionGuard&) = delete;
    bool Start(HWND notifyWindow = nullptr, UINT notifyMessage = 0);
    bool Healthy() const;
    bool Remember(HWND hwnd, DWORD pid, DWORD tid, HRGN original, HRGN before, HRGN after);
    void Forget(HWND hwnd);
    const std::wstring& PropertyName() const;
    void Stop();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
int RunGuard(const wchar_t* name, DWORD parentPid);

class Regions {
public:
    explicit Regions(RegionGuard& guard) : guard_(guard) {}
    ~Regions();
    bool Apply(HWND hwnd, DWORD pid, const RECT& measured,
               const std::vector<RECT>& controls, bool autoHide);
    void Restore(HWND hwnd);
    void RestoreAll();
    void Retain(const std::vector<HWND>& windows);
    bool Contains(HWND hwnd) const {
        for (const auto& state : states_)
            if (state.hwnd == hwnd) return true;
        return false;
    }
    size_t Count() const { return states_.size(); }
    const std::wstring& Error() const { return error_; }
private:
    struct State {
        HWND hwnd{};
        DWORD pid{}, tid{};
        Region original, applied;
    };
    RegionGuard& guard_;
    std::vector<State> states_;
    std::wstring error_;
};
}
