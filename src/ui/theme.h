#pragma once

#include <windows.h>
#include <cstdint>

namespace bm {

struct ThemePalette {
    bool     dark = true;
    COLORREF bg = 0;
    COLORREF cardBg = 0;
    COLORREF cardBorder = 0;
    COLORREF buttonBg = 0;
    COLORREF buttonHover = 0;
    COLORREF buttonActive = 0;
    COLORREF textPrimary = 0;
    COLORREF textSecondary = 0;
    COLORREF accent = 0;
    COLORREF accentHover = 0;
    COLORREF accentText = 0;
    COLORREF trackBg = 0;
    COLORREF thumbBg = 0;
    COLORREF thumbBorder = 0;
    COLORREF badgeBg = 0;
    COLORREF badgeText = 0;
    COLORREF divider = 0;
    COLORREF focusRing = 0;
    COLORREF warningBg = 0;
    COLORREF warningText = 0;
};

bool IsAppsDarkMode();
bool IsSystemTaskbarLight();
COLORREF QueryWindowsAccentColor(bool darkMode);
ThemePalette BuildThemePalette(bool darkMode);

// Applies Windows 11 rounded corners, immersive dark title bar, and subtle border color where supported.
void ApplyModernWindowChrome(HWND hwnd, bool darkMode, bool roundedCorners);

// Applies Windows 11 transient Acrylic backdrop (DWMSBT_TRANSIENTWINDOW) when enabled & supported.
// Returns true if live DWM Acrylic glass is active on the client area.
bool ApplyPopupBackdrop(HWND hwnd, bool darkMode, bool enableTransparency);

// Applies DarkMode_Explorer theme to a Win32 control when darkMode is true.
void ApplyControlDarkTheme(HWND ctrl, bool darkMode);

// DPI helpers
UINT GetEffectiveDpi(HWND hwnd);
inline int ScaleDpi(int px, UINT dpi) noexcept {
    return MulDiv(px, static_cast<int>(dpi), 96);
}

// Create clean Segoe UI font scaled for DPI
HFONT CreateUiFont(UINT dpi, int pointSize, int weight = FW_NORMAL);

} // namespace bm
