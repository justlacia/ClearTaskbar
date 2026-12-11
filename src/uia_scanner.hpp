// SPDX-License-Identifier: MIT
#pragma once
#include <windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cleartaskbar {

struct Layout {
    HWND taskbar{};
    DWORD processId{};
    RECT windowRect{};
    std::vector<RECT> controls; // Physical screen coordinates, not client coordinates.
    bool valid{};
    std::wstring error;
    std::uint64_t generation{};
};

// Owns a windowless MTA thread. No UI Automation objects cross its apartment.
// The receiver debounces dirtyMessage and calls Request again. resultMessage
// means TakeResults contains the newest completed batch.
class UiaScanner {
public:
    UiaScanner(HWND notifyWindow, UINT dirtyMessage, UINT resultMessage);
    ~UiaScanner();
    UiaScanner(const UiaScanner&) = delete;
    UiaScanner& operator=(const UiaScanner&) = delete;
    void AcknowledgeDirty();
    void Request(std::vector<HWND> taskbars, std::uint64_t generation = 0);
    // UINT64_MAX means no unconsumed batch. Empty batches still have a generation.
    std::vector<Layout> TakeResults(std::uint64_t* generation = nullptr);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
