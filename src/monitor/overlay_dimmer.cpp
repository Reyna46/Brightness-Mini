#include "monitor/overlay_dimmer.h"
#include "core/brightness_math.h"

#include <algorithm>

namespace bm {

OverlayDimmer::~OverlayDimmer() {
    DestroyAll();
}

LRESULT CALLBACK OverlayDimmer::OverlayWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCHITTEST:
            return HTTRANSPARENT;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_ERASEBKGND: {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(reinterpret_cast<HDC>(wp), &rc, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            return 1;
        }
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

bool OverlayDimmer::EnsureClassRegistered() {
    if (classRegistered_) return true;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = OverlayWndProc;
    wc.hInstance = hInst_;
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = kOverlayWindowClass;
    if (RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
        classRegistered_ = true;
        return true;
    }
    return false;
}

HWND OverlayDimmer::CreateOverlayWindow(const RECT& bounds, uint8_t alpha) {
    if (!EnsureClassRegistered()) return nullptr;
    const int w = bounds.right - bounds.left;
    const int h = bounds.bottom - bounds.top;
    if (w <= 0 || h <= 0) return nullptr;

    constexpr DWORD kExStyle =
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;

    HWND hwnd = CreateWindowExW(
        kExStyle,
        kOverlayWindowClass,
        L"",
        WS_POPUP,
        bounds.left, bounds.top, w, h,
        nullptr, nullptr, hInst_, nullptr);
    if (!hwnd) return nullptr;

    SetLayeredWindowAttributes(hwnd, 0, alpha, LWA_ALPHA);
    SetWindowPos(hwnd, HWND_TOPMOST, bounds.left, bounds.top, w, h,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    return hwnd;
}

void OverlayDimmer::Apply(const std::vector<MonitorInfo>& monitors, bool softwareDimmingEnabled) {
    // Destroy overlays for monitors no longer present or now requiring alpha == 0
    auto it = overlays_.begin();
    while (it != overlays_.end()) {
        const MonitorInfo* found = nullptr;
        for (const auto& m : monitors) {
            if (m.id == it->monitorId) {
                found = &m;
                break;
            }
        }
        const uint8_t alpha = found
            ? ComputeOverlayAlpha(
                  found->method == ControlMethod::SoftwareOnly,
                  found->brightness,
                  softwareDimmingEnabled ? found->softwareDim : 0)
            : 0;

        if (!found || alpha == 0) {
            if (it->hwnd) DestroyWindow(it->hwnd);
            it = overlays_.erase(it);
        } else {
            ++it;
        }
    }

    // Create or update active overlays
    for (const auto& m : monitors) {
        const bool isSoftwareOnly = (m.method == ControlMethod::SoftwareOnly);
        const uint8_t alpha = ComputeOverlayAlpha(
            isSoftwareOnly,
            m.brightness,
            softwareDimmingEnabled ? m.softwareDim : 0);
        if (alpha == 0) continue;

        OverlayEntry* existing = nullptr;
        for (auto& e : overlays_) {
            if (e.monitorId == m.id) {
                existing = &e;
                break;
            }
        }

        if (!existing) {
            HWND hwnd = CreateOverlayWindow(m.bounds, alpha);
            if (hwnd) {
                overlays_.push_back(OverlayEntry{ m.id, hwnd, m.bounds, alpha });
            }
        } else {
            const bool boundsChanged =
                existing->bounds.left != m.bounds.left ||
                existing->bounds.top != m.bounds.top ||
                existing->bounds.right != m.bounds.right ||
                existing->bounds.bottom != m.bounds.bottom;
            if (existing->alpha != alpha) {
                SetLayeredWindowAttributes(existing->hwnd, 0, alpha, LWA_ALPHA);
                existing->alpha = alpha;
            }
            if (boundsChanged) {
                const int w = m.bounds.right - m.bounds.left;
                const int h = m.bounds.bottom - m.bounds.top;
                SetWindowPos(existing->hwnd, HWND_TOPMOST, m.bounds.left, m.bounds.top, w, h,
                             SWP_NOACTIVATE | SWP_SHOWWINDOW);
                existing->bounds = m.bounds;
            }
        }
    }
}

void OverlayDimmer::DestroyAll() noexcept {
    for (auto& e : overlays_) {
        if (e.hwnd) {
            DestroyWindow(e.hwnd);
        }
    }
    overlays_.clear();
}

} // namespace bm
