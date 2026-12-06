#pragma once

#include <windows.h>
#include <shellapi.h>
#include <string>

namespace bm {

// Lightweight system tray icon with:
// - NOTIFYICON_VERSION_4
// - Adaptive light/dark monochrome sun glyph (zero external files)
// - Automatic TaskbarCreated recovery
// - Zero-idle-CPU mouse wheel support (temporary WH_MOUSE_LL active ONLY while hovering tray icon)
class TrayIcon {
public:
    TrayIcon() = default;
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    bool Create(HWND hostHwnd, HINSTANCE hInst, UINT callbackMsg);
    void Destroy() noexcept;

    void RecreateAfterTaskbarRestart();
    void UpdateThemeAndDpi();
    void SetTooltip(const std::wstring& text);
    bool GetIconRect(RECT& outRect) const noexcept;

    // Called from host WndProc when WM_MOUSEMOVE arrives via tray callback
    void OnTrayMouseMove();
    // Called from host WndProc on hover-leave timer tick
    void OnHoverTimerTick();
    // Disarm hook immediately (e.g., popup opened or shutdown)
    void DisarmWheelHook() noexcept;

    static constexpr UINT_PTR kHoverTimerId = 41;

private:
    HICON BuildAdaptiveSunIcon(bool lightTaskbar, UINT dpi) const;
    void  ArmWheelHook();
    static LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam);

    HWND      hostHwnd_ = nullptr;
    HINSTANCE hInst_ = nullptr;
    UINT      callbackMsg_ = 0;
    HICON     icon_ = nullptr;
    bool      added_ = false;
    std::wstring tooltip_ = L"Brightness Mini";

    HHOOK     wheelHook_ = nullptr;
    RECT      cachedTrayRect_{};
    bool      hoverTimerRunning_ = false;

    static TrayIcon* sActiveHookOwner_;
};

} // namespace bm
