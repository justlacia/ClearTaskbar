#include "regions.hpp"
#include <objbase.h>
#include <new>

namespace cleartaskbar {
namespace {
constexpr size_t kMaxTaskbars = 16;
constexpr DWORD kMaxRegionBytes = 32768;
constexpr DWORD kMagic = 0x43544733;
struct RegionData {
    DWORD size{};
    alignas(RGNDATA) BYTE bytes[kMaxRegionBytes]{};
};
struct Snapshot {
    UINT64 hwnd{};
    DWORD pid{}, tid{};
    RegionData original, before, after;
};
struct Slot {
    alignas(LONG) volatile LONG active{};
    Snapshot snapshots[2];
};
struct Shared { DWORD magic{}, parentPid{}; Slot slots[kMaxTaskbars]; };
void Close(HANDLE& handle) { if (handle) CloseHandle(handle); handle = nullptr; }
LONG Active(Slot& slot) { return InterlockedCompareExchange(&slot.active, 0, 0); }
void Clear(Slot& slot) {
    const LONG next = 1 - Active(slot);
    slot.snapshots[next].hwnd = 0;
    // A tombstone needs no other fields. Never modify the published snapshot.
    InterlockedExchange(&slot.active, next);
}
Region Decode(const RegionData& saved) {
    if (!saved.size || saved.size > kMaxRegionBytes) return {};
    const auto data = reinterpret_cast<const RGNDATA*>(saved.bytes);
    if (saved.size < sizeof(RGNDATAHEADER) || data->rdh.dwSize != sizeof(RGNDATAHEADER) ||
        data->rdh.iType != RDH_RECTANGLES ||
        data->rdh.nCount > (saved.size - sizeof(RGNDATAHEADER)) / sizeof(RECT)) return {};
    return Region(ExtCreateRegion(nullptr, saved.size, data));
}
bool Encode(HRGN region, RegionData& saved) {
    saved.size = region ? GetRegionData(region, 0, nullptr) : 0;
    return !region || (saved.size > 0 && saved.size <= kMaxRegionBytes &&
        GetRegionData(region, saved.size, reinterpret_cast<RGNDATA*>(saved.bytes)) == saved.size);
}
bool Lock(HANDLE mutex) {
    const DWORD result = WaitForSingleObject(mutex, 1500);
    return result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
}
bool IsTaskbar(HWND hwnd) {
    wchar_t name[64]{};
    return GetClassNameW(hwnd, name, 64) &&
        (lstrcmpW(name, L"Shell_TrayWnd") == 0 || lstrcmpW(name, L"Shell_SecondaryTrayWnd") == 0);
}
bool Matches(const RegionData& expected, HRGN current, bool hasRegion, bool& valid) {
    if (!expected.size) return !hasRegion;
    auto decoded = Decode(expected);
    if (!decoded) { valid = false; return false; }
    return hasRegion && EqualRgn(decoded.get(), current);
}
// true: recovered, destroyed, or no longer ours. false: preserve and retry.
bool Recover(const Snapshot& saved, const std::wstring& property, DWORD parentPid) {
    const auto hwnd = reinterpret_cast<HWND>(saved.hwnd);
    const auto marker = reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(parentPid));
    DWORD pid{};
    if (GetWindowThreadProcessId(hwnd, &pid) != saved.tid || pid != saved.pid ||
        !IsTaskbar(hwnd) || GetPropW(hwnd, property.c_str()) != marker) return true;
    Region current(CreateRectRgn(0, 0, 0, 0));
    if (!current) return false;
    const bool hasRegion = GetWindowRgn(hwnd, current.get()) != ERROR;
    bool valid = true;
    const bool before = Matches(saved.before, current.get(), hasRegion, valid);
    const bool after = Matches(saved.after, current.get(), hasRegion, valid);
    if (!valid) return false;
    if (before || after) {
        auto original = Decode(saved.original);
        if (saved.original.size && !original) return false;
        // Check again after allocation/decoding, before touching a foreign HWND.
        if (GetWindowThreadProcessId(hwnd, &pid) != saved.tid || pid != saved.pid ||
            !IsTaskbar(hwnd) || GetPropW(hwnd, property.c_str()) != marker) return true;
        if (!SetWindowRgn(hwnd, original.get(), TRUE)) return false;
        original.release();
    }
    // A different current region belongs to Explorer or another tool.
    if (GetPropW(hwnd, property.c_str()) == marker) RemovePropW(hwnd, property.c_str());
    return true;
}
}
struct RegionGuard::Impl {
    std::wstring name, property;
    HANDLE mapping{}, mutex{}, stop{}, ready{}, process{}, processWait{};
    Shared* shared{};
    HWND notifyWindow{};
    UINT notifyMessage{};
    static VOID CALLBACK ProcessDied(PVOID context, BOOLEAN) {
        auto& self = *static_cast<Impl*>(context);
        if (self.notifyWindow && self.notifyMessage)
            PostMessageW(self.notifyWindow, self.notifyMessage, 0, 0);
    }
};
RegionGuard::RegionGuard() : impl_(std::make_unique<Impl>()) {}
RegionGuard::~RegionGuard() { Stop(); }
bool RegionGuard::Start(HWND notifyWindow, UINT notifyMessage) {
    if (Healthy()) return true;
    Stop();
    GUID guid{};
    if (FAILED(CoCreateGuid(&guid))) return false;
    wchar_t id[40]{}; StringFromGUID2(guid, id, 40);
    auto& p = *impl_;
    p.name = L"Local\\ClearTaskbar.Region." + std::wstring(id);
    p.property = L"ClearTaskbar.Region." + std::wstring(id);
    p.mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), p.name.c_str());
    if (!p.mapping || GetLastError() == ERROR_ALREADY_EXISTS) { Stop(); return false; }
    p.mutex = CreateMutexW(nullptr, FALSE, (p.name + L".mutex").c_str());
    p.stop = CreateEventW(nullptr, TRUE, FALSE, (p.name + L".stop").c_str());
    p.ready = CreateEventW(nullptr, TRUE, FALSE, (p.name + L".ready").c_str());
    if (!p.mapping || !p.mutex || !p.stop || !p.ready) { Stop(); return false; }
    p.shared = static_cast<Shared*>(MapViewOfFile(p.mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
    if (!p.shared) { Stop(); return false; }
    // Fresh pagefile-backed mappings are zero-initialized by Windows.
    p.shared->magic = kMagic; p.shared->parentPid = GetCurrentProcessId();
    wchar_t path[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, path, 32768);
    if (!length || length >= 32768) { Stop(); return false; }
    std::wstring args = L"\"" + std::wstring(path) + L"\" --guard \"" + p.name + L"\" " + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW startup{sizeof(startup)}; PROCESS_INFORMATION pi{};
    if (!CreateProcessW(path, args.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &startup, &pi)) { Stop(); return false; }
    CloseHandle(pi.hThread); p.process = pi.hProcess;
    HANDLE handles[]{p.ready, p.process};
    if (WaitForMultipleObjects(2, handles, FALSE, 5000) != WAIT_OBJECT_0) { Stop(); return false; }
    p.notifyWindow = notifyWindow; p.notifyMessage = notifyMessage;
    if (notifyWindow && notifyMessage && !RegisterWaitForSingleObject(&p.processWait, p.process,
        Impl::ProcessDied, &p, INFINITE, WT_EXECUTEONLYONCE)) { Stop(); return false; }
    return Healthy();
}
bool RegionGuard::Healthy() const {
    return impl_->process && WaitForSingleObject(impl_->process, 0) == WAIT_TIMEOUT;
}
const std::wstring& RegionGuard::PropertyName() const { return impl_->property; }
bool RegionGuard::Remember(HWND hwnd, DWORD pid, DWORD tid, HRGN original, HRGN before, HRGN after) {
    auto& p = *impl_;
    if (!Healthy() || !p.shared || !Lock(p.mutex)) return false;
    Slot* target = nullptr;
    Slot* empty = nullptr;
    for (auto& slot : p.shared->slots) {
        const auto& current = slot.snapshots[Active(slot)];
        if (current.hwnd == reinterpret_cast<UINT64>(hwnd)) { target = &slot; break; }
        if (!current.hwnd && !empty) empty = &slot;
    }
    if (!target) target = empty;
    if (target) {
        const LONG inactive = 1 - Active(*target);
        auto& next = target->snapshots[inactive];
        next.hwnd = reinterpret_cast<UINT64>(hwnd);
        next.pid = pid;
        next.tid = tid;
        if (!Encode(original, next.original) || !Encode(before, next.before) || !Encode(after, next.after)) {
            ReleaseMutex(p.mutex);
            return false;
        }
        // Interlocked publication is a full memory barrier. A crash during the
        // large copy leaves the old buffer valid, even with an abandoned mutex.
        // Both sides of SetWindowRgn are recoverable after publication.
        InterlockedExchange(&target->active, inactive);
    }
    ReleaseMutex(p.mutex);
    return target != nullptr;
}
void RegionGuard::Forget(HWND hwnd) {
    auto& p = *impl_;
    if (!p.shared || !Lock(p.mutex)) return;
    for (auto& slot : p.shared->slots)
        if (slot.snapshots[Active(slot)].hwnd == reinterpret_cast<UINT64>(hwnd)) Clear(slot);
    ReleaseMutex(p.mutex);
}
void RegionGuard::Stop() {
    auto& p = *impl_;
    // Drain callbacks before their Impl context is reset/freed. Normal shutdown
    // must not generate the unexpected-guard-death notification.
    if (p.processWait) { UnregisterWaitEx(p.processWait, INVALID_HANDLE_VALUE); p.processWait = nullptr; }
    if (p.stop) SetEvent(p.stop);
    if (p.process) WaitForSingleObject(p.process, 2000);
    if (p.shared) UnmapViewOfFile(p.shared);
    p.shared = nullptr; p.notifyWindow = nullptr; p.notifyMessage = 0;
    Close(p.process); Close(p.ready); Close(p.stop); Close(p.mutex); Close(p.mapping);
}
int RunGuard(const wchar_t* name, DWORD parentPid) {
    const std::wstring base(name);
    if (!base.starts_with(L"Local\\ClearTaskbar.Region.")) return 2;
    HANDLE mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
    HANDLE mutex = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, (base + L".mutex").c_str());
    HANDLE stop = OpenEventW(SYNCHRONIZE, FALSE, (base + L".stop").c_str());
    HANDLE ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, (base + L".ready").c_str());
    HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
    auto data = mapping ? static_cast<Shared*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared))) : nullptr;
    int result = 2;
    if (data && mutex && stop && ready && parent && data->magic == kMagic && data->parentPid == parentPid) {
        SetEvent(ready);
        HANDLE waits[]{parent, stop};
        if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_FAILED) {
            const auto property = base.substr(6); // drop Local\ prefix
            result = 3;
            for (unsigned attempt = 0; attempt != 4; ++attempt) {
                if (attempt) Sleep(50 * attempt);
                if (!Lock(mutex)) continue;
                bool pending = false;
                for (auto& slot : data->slots) {
                    const auto& saved = slot.snapshots[Active(slot)];
                    if (!saved.hwnd) continue;
                    if (Recover(saved, property, parentPid)) Clear(slot);
                    else pending = true;
                }
                ReleaseMutex(mutex);
                if (!pending) { result = 0; break; }
            }
            // Failed restores retain their marker and snapshot; never report
            // success or discard ownership after an allocation/API failure.
        }
    }
    if (data) UnmapViewOfFile(data);
    Close(parent); Close(ready); Close(stop); Close(mutex); Close(mapping);
    return result;
}
}
