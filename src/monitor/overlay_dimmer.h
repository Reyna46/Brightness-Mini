#pragma once

#include "core/types.h"
#include <windows.h>
#include <string>
#include <vector>

namespace bm {

// Lazy per-monitor click-through software dimming overlay manager (UI-thread owned).
// Creates zero windows until dimming alpha > 0, and destroys windows immediately at alpha == 0.
class OverlayDimmer {
public:
    OverlayDimmer() = default;
    ~OverlayDimmer();

    OverlayDimmer(const OverlayDimmer&) = delete;
    OverlayDimmer& operator=(const OverlayDimmer&) = delete;

    void Initialize(HINSTANCE hInst) noexcept { hInst_ = hInst; }

    // Apply overlay state for current monitors. Destroys overlays whose alpha is 0 or monitor vanished.
    void Apply(const std::vector<MonitorInfo>& monitors, bool softwareDimmingEnabled);

    // Emergency recovery / shutdown: immediately destroy all software dimming windows.
    void DestroyAll() noexcept;

    bool HasActiveOverlays() const noexcept { return !overlays_.empty(); }

private:
    struct OverlayEntry {
        std::wstring monitorId;
        HWND         hwnd = nullptr;
        RECT         bounds{};
        uint8_t      alpha = 0;
    };

    bool EnsureClassRegistered();
    HWND CreateOverlayWindow(const RECT& bounds, uint8_t alpha);
    static LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    HINSTANCE                 hInst_ = nullptr;
    bool                      classRegistered_ = false;
    std::vector<OverlayEntry> overlays_;
};

} // namespace bm
