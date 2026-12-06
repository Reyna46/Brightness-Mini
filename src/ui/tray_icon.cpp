#include "ui/tray_icon.h"
#include "ui/theme.h"
#include "core/types.h"
#include "resource.h"

#include <cmath>
#include <vector>

namespace bm {

namespace {
constexpr UINT kTrayIconUid = 1;
} // namespace

TrayIcon* TrayIcon::sActiveHookOwner_ = nullptr;

TrayIcon::~TrayIcon() {
    Destroy();
}

HICON TrayIcon::BuildAdaptiveSunIcon(bool lightTaskbar, UINT dpi) const {
    const int size = std::max(16, ScaleDpi(16, dpi));
    BITMAPV5HEADER bi{};
    bi.bV5Size        = sizeof(bi);
    bi.bV5Width       = size;
    bi.bV5Height      = -size; // top-down
    bi.bV5Planes      = 1;
    bi.bV5BitCount    = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask     = 0x00FF0000;
    bi.bV5GreenMask   = 0x0000FF00;
    bi.bV5BlueMask    = 0x000000FF;
    bi.bV5AlphaMask   = 0xFF000000;

    uint32_t* pixels = nullptr;
    HDC screenDc = GetDC(nullptr);
    HBITMAP colorBmp = CreateDIBSection(screenDc, reinterpret_cast<BITMAPINFO*>(&bi),
                                        DIB_RGB_COLORS, reinterpret_cast<void**>(&pixels), nullptr, 0);
    ReleaseDC(nullptr, screenDc);

    if (!colorBmp || !pixels) {
        if (colorBmp) DeleteObject(colorBmp);
        return LoadIconW(hInst_, MAKEINTRESOURCEW(IDI_APP_ICON));
    }

    // Supersampled 4x4 analytic sun glyph (crisp at 16px, 20px, 24px, 32px!)
    const uint8_t cr = lightTaskbar ? 28 : 250;
    const uint8_t cg = lightTaskbar ? 28 : 250;
    const uint8_t cb = lightTaskbar ? 28 : 250;

    const float half = static_cast<float>(size) * 0.5f;
    const float coreR = static_cast<float>(size) * 0.22f;
    const float rayIn = static_cast<float>(size) * 0.31f;
    const float rayOut = static_cast<float>(size) * 0.46f;
    const float rayHalfW = std::max(0.65f, static_cast<float>(size) * 0.048f);

    constexpr float kDirs[8][2] = {
        { 1.0f, 0.0f }, { 0.70710678f, 0.70710678f },
        { 0.0f, 1.0f }, { -0.70710678f, 0.70710678f },
        { -1.0f, 0.0f }, { -0.70710678f, -0.70710678f },
        { 0.0f, -1.0f }, { 0.70710678f, -0.70710678f }
    };

    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            int hits = 0;
            for (int sy = 0; sy < 4; ++sy) {
                for (int sx = 0; sx < 4; ++sx) {
                    const float px = static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) * 0.25f - half;
                    const float py = static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) * 0.25f - half;
                    const float dist2 = px * px + py * py;
                    if (dist2 <= coreR * coreR) {
                        ++hits;
                        continue;
                    }
                    bool onRay = false;
                    for (int r = 0; r < 8; ++r) {
                        const float proj = px * kDirs[r][0] + py * kDirs[r][1];
                        if (proj >= rayIn && proj <= rayOut) {
                            const float perp = std::fabs(px * (-kDirs[r][1]) + py * kDirs[r][0]);
                            if (perp <= rayHalfW) {
                                onRay = true;
                                break;
                            }
                        } else {
                            // Round caps
                            const float capDistInX = px - kDirs[r][0] * rayIn;
                            const float capDistInY = py - kDirs[r][1] * rayIn;
                            const float capDistOutX = px - kDirs[r][0] * rayOut;
                            const float capDistOutY = py - kDirs[r][1] * rayOut;
                            if (capDistInX * capDistInX + capDistInY * capDistInY <= rayHalfW * rayHalfW ||
                                capDistOutX * capDistOutX + capDistOutY * capDistOutY <= rayHalfW * rayHalfW) {
                                onRay = true;
                                break;
                            }
                        }
                    }
                    if (onRay) ++hits;
                }
            }
            const uint8_t a = static_cast<uint8_t>((hits * 255 + 8) / 16);
            // Premultiplied BGRA
            const uint8_t pr = static_cast<uint8_t>((cr * a + 127) / 255);
            const uint8_t pg = static_cast<uint8_t>((cg * a + 127) / 255);
            const uint8_t pb = static_cast<uint8_t>((cb * a + 127) / 255);
            pixels[y * size + x] = (static_cast<uint32_t>(a) << 24) |
                                   (static_cast<uint32_t>(pr) << 16) |
                                   (static_cast<uint32_t>(pg) << 8) |
                                   static_cast<uint32_t>(pb);
        }
    }

    HBITMAP maskBmp = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = maskBmp;
    ii.hbmColor = colorBmp;
    HICON hIcon = CreateIconIndirect(&ii);

    DeleteObject(colorBmp);
    if (maskBmp) DeleteObject(maskBmp);
    return hIcon ? hIcon : LoadIconW(hInst_, MAKEINTRESOURCEW(IDI_APP_ICON));
}

bool TrayIcon::Create(HWND hostHwnd, HINSTANCE hInst, UINT callbackMsg) {
    hostHwnd_ = hostHwnd;
    hInst_ = hInst;
    callbackMsg_ = callbackMsg;

    const UINT dpi = GetEffectiveDpi(hostHwnd_);
    icon_ = BuildAdaptiveSunIcon(IsSystemTaskbarLight(), dpi);

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hostHwnd_;
    nid.uID = kTrayIconUid;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = callbackMsg_;
    nid.hIcon = icon_;
    lstrcpynW(nid.szTip, tooltip_.c_str(), ARRAYSIZE(nid.szTip));

    if (!Shell_NotifyIconW(NIM_ADD, &nid)) {
        return false;
    }
    added_ = true;

    nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &nid);
    return true;
}

void TrayIcon::Destroy() noexcept {
    DisarmWheelHook();
    if (added_ && hostHwnd_) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = hostHwnd_;
        nid.uID = kTrayIconUid;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        added_ = false;
    }
    if (icon_) {
        DestroyIcon(icon_);
        icon_ = nullptr;
    }
}

void TrayIcon::RecreateAfterTaskbarRestart() {
    added_ = false;
    if (icon_) {
        DestroyIcon(icon_);
        icon_ = nullptr;
    }
    if (hostHwnd_) {
        Create(hostHwnd_, hInst_, callbackMsg_);
    }
}

void TrayIcon::UpdateThemeAndDpi() {
    if (!added_ || !hostHwnd_) return;
    const UINT dpi = GetEffectiveDpi(hostHwnd_);
    HICON newIcon = BuildAdaptiveSunIcon(IsSystemTaskbarLight(), dpi);
    if (!newIcon) return;

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hostHwnd_;
    nid.uID = kTrayIconUid;
    nid.uFlags = NIF_ICON;
    nid.hIcon = newIcon;
    Shell_NotifyIconW(NIM_MODIFY, &nid);

    if (icon_) DestroyIcon(icon_);
    icon_ = newIcon;
}

void TrayIcon::SetTooltip(const std::wstring& text) {
    tooltip_ = text;
    if (!added_ || !hostHwnd_) return;

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hostHwnd_;
    nid.uID = kTrayIconUid;
    nid.uFlags = NIF_TIP | NIF_SHOWTIP;
    lstrcpynW(nid.szTip, tooltip_.c_str(), ARRAYSIZE(nid.szTip));
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

bool TrayIcon::GetIconRect(RECT& outRect) const noexcept {
    if (!added_ || !hostHwnd_) return false;
    NOTIFYICONIDENTIFIER id{};
    id.cbSize = sizeof(id);
    id.hWnd = hostHwnd_;
    id.uID = kTrayIconUid;
    return SUCCEEDED(Shell_NotifyIconGetRect(&id, &outRect));
}

void TrayIcon::OnTrayMouseMove() {
    if (!GetIconRect(cachedTrayRect_)) {
        return;
    }
    // Expand hit rect slightly by 4px so wheel gestures on tray icon edge feel generous
    InflateRect(&cachedTrayRect_, 4, 4);
    ArmWheelHook();
}

void TrayIcon::ArmWheelHook() {
    if (!wheelHook_) {
        sActiveHookOwner_ = this;
        wheelHook_ = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, hInst_, 0);
        if (!wheelHook_) {
            sActiveHookOwner_ = nullptr;
            return;
        }
    }
    if (!hoverTimerRunning_ && hostHwnd_) {
        SetTimer(hostHwnd_, kHoverTimerId, 350, nullptr);
        hoverTimerRunning_ = true;
    }
}

void TrayIcon::DisarmWheelHook() noexcept {
    if (hoverTimerRunning_ && hostHwnd_) {
        KillTimer(hostHwnd_, kHoverTimerId);
        hoverTimerRunning_ = false;
    }
    if (wheelHook_) {
        UnhookWindowsHookEx(wheelHook_);
        wheelHook_ = nullptr;
    }
    if (sActiveHookOwner_ == this) {
        sActiveHookOwner_ = nullptr;
    }
}

void TrayIcon::OnHoverTimerTick() {
    POINT pt{};
    if (!GetCursorPos(&pt) || !PtInRect(&cachedTrayRect_, pt)) {
        DisarmWheelHook();
    }
}

LRESULT CALLBACK TrayIcon::LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && sActiveHookOwner_) {
        const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
        if (wParam == WM_MOUSEWHEEL && ms) {
            if (PtInRect(&sActiveHookOwner_->cachedTrayRect_, ms->pt)) {
                const short delta = static_cast<short>(HIWORD(ms->mouseData));
                if (delta != 0 && sActiveHookOwner_->hostHwnd_) {
                    PostMessageW(sActiveHookOwner_->hostHwnd_, WM_APP_TRAY_WHEEL,
                                 static_cast<WPARAM>(delta), 0);
                    return 1; // Consume wheel event over tray icon
                }
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

} // namespace bm
