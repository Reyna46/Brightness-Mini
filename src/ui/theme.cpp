#include "ui/theme.h"

#include <dwmapi.h>
#include <shellscalingapi.h>
#include <uxtheme.h>
#include <algorithm>

namespace bm {

namespace {

bool ReadPersonalizeDword(const wchar_t* valueName, DWORD& outVal) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = sizeof(outVal);
    const LSTATUS st = RegQueryValueExW(hKey, valueName, nullptr, &type,
                                        reinterpret_cast<LPBYTE>(&outVal), &size);
    RegCloseKey(hKey);
    return (st == ERROR_SUCCESS && type == REG_DWORD);
}

COLORREF LightenColor(COLORREF c, int delta) noexcept {
    const int r = std::min(255, static_cast<int>(GetRValue(c)) + delta);
    const int g = std::min(255, static_cast<int>(GetGValue(c)) + delta);
    const int b = std::min(255, static_cast<int>(GetBValue(c)) + delta);
    return RGB(r, g, b);
}

COLORREF DarkenColor(COLORREF c, int delta) noexcept {
    const int r = std::max(0, static_cast<int>(GetRValue(c)) - delta);
    const int g = std::max(0, static_cast<int>(GetGValue(c)) - delta);
    const int b = std::max(0, static_cast<int>(GetBValue(c)) - delta);
    return RGB(r, g, b);
}

} // namespace

bool IsAppsDarkMode() {
    DWORD val = 1;
    if (ReadPersonalizeDword(L"AppsUseLightTheme", val)) {
        return val == 0;
    }
    return true;
}

bool IsSystemTaskbarLight() {
    DWORD val = 0;
    if (ReadPersonalizeDword(L"SystemUsesLightTheme", val)) {
        return val != 0;
    }
    return false;
}

COLORREF QueryWindowsAccentColor(bool darkMode) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", 0, KEY_QUERY_VALUE, &hKey) == ERROR_SUCCESS) {
        DWORD abgr = 0;
        DWORD type = 0;
        DWORD size = sizeof(abgr);
        const LSTATUS st = RegQueryValueExW(hKey, L"AccentColor", nullptr, &type,
                                            reinterpret_cast<LPBYTE>(&abgr), &size);
        RegCloseKey(hKey);
        if (st == ERROR_SUCCESS && type == REG_DWORD) {
            const BYTE r = static_cast<BYTE>(abgr & 0xFF);
            const BYTE g = static_cast<BYTE>((abgr >> 8) & 0xFF);
            const BYTE b = static_cast<BYTE>((abgr >> 16) & 0xFF);
            COLORREF c = RGB(r, g, b);
            // Boost luminance slightly on dark backgrounds for Win11 contrast compliance
            return darkMode ? LightenColor(c, 42) : c;
        }
    }
    return darkMode ? RGB(96, 205, 255) : RGB(0, 103, 192);
}

ThemePalette BuildThemePalette(bool darkMode) {
    ThemePalette p{};
    p.dark = darkMode;
    p.accent = QueryWindowsAccentColor(darkMode);

    if (darkMode) {
        p.bg            = RGB(32, 32, 32);
        p.cardBg        = RGB(43, 43, 43);
        p.cardBorder    = RGB(58, 58, 58);
        p.buttonBg      = RGB(50, 50, 50);
        p.buttonHover   = RGB(62, 62, 62);
        p.buttonActive  = RGB(74, 74, 74);
        p.textPrimary   = RGB(243, 243, 243);
        p.textSecondary = RGB(168, 168, 168);
        p.accentHover   = LightenColor(p.accent, 18);
        p.accentText    = RGB(18, 18, 18);
        p.trackBg       = RGB(78, 78, 78);
        p.thumbBg       = RGB(66, 66, 66);
        p.thumbBorder   = RGB(110, 110, 110);
        p.badgeBg       = RGB(56, 56, 56);
        p.badgeText     = RGB(196, 196, 196);
        p.divider       = RGB(54, 54, 54);
        p.focusRing     = RGB(255, 255, 255);
        p.warningBg     = RGB(74, 48, 22);
        p.warningText   = RGB(255, 206, 112);
    } else {
        p.bg            = RGB(243, 243, 243);
        p.cardBg        = RGB(252, 252, 252);
        p.cardBorder    = RGB(224, 224, 224);
        p.buttonBg      = RGB(248, 248, 248);
        p.buttonHover   = RGB(236, 236, 236);
        p.buttonActive  = RGB(225, 225, 225);
        p.textPrimary   = RGB(26, 26, 26);
        p.textSecondary = RGB(96, 96, 96);
        p.accentHover   = DarkenColor(p.accent, 16);
        p.accentText    = RGB(255, 255, 255);
        p.trackBg       = RGB(205, 205, 205);
        p.thumbBg       = RGB(255, 255, 255);
        p.thumbBorder   = RGB(180, 180, 180);
        p.badgeBg       = RGB(234, 234, 234);
        p.badgeText     = RGB(82, 82, 82);
        p.divider       = RGB(226, 226, 226);
        p.focusRing     = RGB(0, 0, 0);
        p.warningBg     = RGB(255, 244, 206);
        p.warningText   = RGB(157, 93, 0);
    }
    return p;
}

void ApplyModernWindowChrome(HWND hwnd, bool darkMode, bool roundedCorners) {
    if (!hwnd) return;

    const BOOL darkVal = darkMode ? TRUE : FALSE;
    // DWMWA_USE_IMMERSIVE_DARK_MODE (20 on Win10 20H1+/Win11, 19 on older Win10)
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &darkVal, sizeof(darkVal)))) {
        DwmSetWindowAttribute(hwnd, 19, &darkVal, sizeof(darkVal));
    }

    if (roundedCorners) {
        // DWMWA_WINDOW_CORNER_PREFERENCE = 33, DWMWCP_ROUND = 2
        const DWORD pref = 2;
        DwmSetWindowAttribute(hwnd, 33, &pref, sizeof(pref));

        // DWMWA_BORDER_COLOR = 34
        const COLORREF border = darkMode ? RGB(68, 68, 68) : RGB(205, 205, 205);
        DwmSetWindowAttribute(hwnd, 34, &border, sizeof(border));
    }
}

bool ApplyPopupBackdrop(HWND hwnd, bool darkMode, bool enableTransparency) {
    ApplyModernWindowChrome(hwnd, darkMode, true);
    if (!hwnd) return false;

    // DWMWA_SYSTEMBACKDROP_TYPE = 38
    // DWMSBT_NONE = 1, DWMSBT_MAINWINDOW (Mica) = 2, DWMSBT_TRANSIENTWINDOW (Acrylic) = 3
    if (enableTransparency) {
        const DWORD backdrop = 3; // Acrylic flyout
        if (SUCCEEDED(DwmSetWindowAttribute(hwnd, 38, &backdrop, sizeof(backdrop)))) {
            const MARGINS margins{ -1, -1, -1, -1 };
            if (SUCCEEDED(DwmExtendFrameIntoClientArea(hwnd, &margins))) {
                return true;
            }
        }
    } else {
        const DWORD backdrop = 1; // None (solid)
        DwmSetWindowAttribute(hwnd, 38, &backdrop, sizeof(backdrop));
        const MARGINS margins{ 0, 0, 0, 0 };
        DwmExtendFrameIntoClientArea(hwnd, &margins);
    }
    return false;
}

void ApplyControlDarkTheme(HWND ctrl, bool darkMode) {
    if (!ctrl) return;
    SetWindowTheme(ctrl, darkMode ? L"DarkMode_Explorer" : L"Explorer", nullptr);
}

UINT GetEffectiveDpi(HWND hwnd) {
    if (hwnd) {
        using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
        static auto fn = reinterpret_cast<GetDpiForWindowFn>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")));
        if (fn) {
            const UINT dpi = fn(hwnd);
            if (dpi >= 96) return dpi;
        }
    }
    HDC hdc = GetDC(nullptr);
    const UINT dpi = hdc ? static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX)) : 96U;
    if (hdc) ReleaseDC(nullptr, hdc);
    return dpi >= 96 ? dpi : 96U;
}

HFONT CreateUiFont(UINT dpi, int pointSize, int weight) {
    LOGFONTW lf{};
    lf.lfHeight = -MulDiv(pointSize, static_cast<int>(dpi), 72);
    lf.lfWeight = weight;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lstrcpynW(lf.lfFaceName, L"Segoe UI", LF_FACESIZE);
    return CreateFontIndirectW(&lf);
}

} // namespace bm
