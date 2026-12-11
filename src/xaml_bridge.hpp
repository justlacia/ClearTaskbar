// SPDX-License-Identifier: MIT
#pragma once
#include <windows.h>
#include <memory>

namespace cleartaskbar {
inline constexpr UINT kXamlStatusMessage = WM_APP + 41;
inline constexpr int kXamlPayloadResource = 201;
inline constexpr GUID kXamlPayloadClsid{0x959ae998, 0x6027, 0x4ee3,
    {0x8b, 0x98, 0x75, 0xef, 0xcb, 0x63, 0xf0, 0xd1}};

// Private, versioned same-user IPC. Never a public command endpoint.
struct XamlSharedState {
    DWORD magic;
    DWORD version;
    DWORD ownerPid;
    DWORD targetPid;
    UINT64 ownerWindow;
    volatile LONG enabled;
    volatile LONG stopping;
    volatile LONG appliedCount;
    volatile LONG lastError;
};
inline constexpr DWORD kXamlMagic = 0x42585443;

class XamlBridge final {
public:
    XamlBridge();
    ~XamlBridge();
    XamlBridge(const XamlBridge&) = delete;
    XamlBridge& operator=(const XamlBridge&) = delete;
    // Starts a tracked worker; E_PENDING means attachment is in progress.
    // Listen for kXamlStatusMessage on owner to read LastError/AppliedCount.
    HRESULT Start(HWND owner, DWORD explorerPid, bool enabled = true) noexcept;
    void SetEnabled(bool enabled) noexcept;
    // Requests restoration and allows up to three seconds for acknowledgment.
    // A hung Explorer cannot be forcibly repaired without risking its process.
    HRESULT Stop() noexcept;
    HRESULT LastError() const noexcept;
    void ResetCandidates() noexcept { visited_ = 0; candidatePid_ = 0; }
    bool HasNextCandidate() const noexcept;
    LONG AppliedCount() const noexcept;
private:
    struct State;
    std::shared_ptr<State> state_;
    UINT64 visited_{};
    DWORD candidatePid_{};
    HRESULT error_ = S_FALSE;
};
}
