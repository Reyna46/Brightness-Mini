#pragma once

#include "core/types.h"
#include "ui/theme.h"

#include <windows.h>
#include <functional>
#include <string>
#include <vector>

namespace bm {

struct PopupCallbacks {
    std::function<void(int brightness)>                          onMasterChanged;
    std::function<void(const std::wstring& id, int brightness)>  onMonitorBrightnessChanged;
    std::function<void(const std::wstring& id, int softwareDim)> onMonitorSoftwareDimChanged;
    std::function<void(bool enabled, int kelvin)>                onFluxChanged;
    std::function<void(bool autoSchedule)>                       onFluxAutoToggled;
    std::function<void(int presetIndex)>                         onPresetSelected; // 0=Night,1=Read,2=Work,3=Game,4=Day
    std::function<void()>                                        onRefreshRequested;
    std::function<void(int initialTab)>                          onControlCenterRequested;
    std::function<void(bool enable)>                             onStartupToggled;
    std::function<void(bool enable)>                             onSoftwareDimToggled;
    std::function<void()>                                        onTurnOffMonitors;
    std::function<void()>                                        onRecoverDimming;
};

// Lightweight, original Windows 11-inspired custom GDI tray popup.
// Releases backbuffer & fonts when hidden to maintain minimal idle memory.
class PopupWindow {
public:
    PopupWindow() = default;
    ~PopupWindow();

    PopupWindow(const PopupWindow&) = delete;
    PopupWindow& operator=(const PopupWindow&) = delete;

    void Initialize(HINSTANCE hInst, PopupCallbacks callbacks);
    void Destroy() noexcept;

    void Toggle(const RECT* anchorRect, const std::vector<MonitorInfo>& monitors, const AppConfig& cfg);
    void Show(const RECT* anchorRect, const std::vector<MonitorInfo>& monitors, const AppConfig& cfg);
    void Hide() noexcept;
    bool IsVisible() const noexcept;

    void UpdateData(const std::vector<MonitorInfo>& monitors, const AppConfig& cfg);
    void RefreshTheme();

    HWND Handle() const noexcept { return hwnd_; }

private:
    enum class ControlKind : uint8_t {
        HeaderRefresh,
        HeaderControlCenter,
        MasterSlider,
        MonitorSlider,
        MonitorDimSlider,
        FluxAutoToggle,
        FluxSlider,
        PresetNight,
        PresetReading,
        PresetWork,
        PresetGaming,
        PresetDay,
        FooterStartup,
        FooterExtraDim,
        FooterMonitorsOff,
        FooterRecover
    };

    struct ControlItem {
        ControlKind  kind = ControlKind::MasterSlider;
        int          monitorIndex = -1;
        RECT         hitRect{};
        RECT         trackRect{};
    };

    bool EnsureWindowCreated();
    void EnsureFonts();
    void ReleaseFonts() noexcept;
    void ReleaseBackBuffer() noexcept;

    void RecalculateLayout(int& outWidth, int& outHeight);
    void PositionNearAnchor(const RECT* anchorRect, int width, int height);
    void Repaint();
    void PaintContent(HDC hdc, int width, int height);

    void DrawRoundedRect(HDC hdc, const RECT& rc, int radius, COLORREF fill, COLORREF border) const;
    void DrawSlider(HDC hdc, const ControlItem& item, int value, int maxVal, bool hovered, bool focused, bool isDimSlider) const;
    void DrawSunGlyph(HDC hdc, int cx, int cy, int r, COLORREF color) const;

    int  HitTest(POINT pt) const noexcept;
    int  SliderValueFromX(const ControlItem& item, int x, int maxVal) const noexcept;
    void ApplySliderValue(const ControlItem& item, int value);
    void ActivateControl(int index);
    void AdjustFocusedSlider(int delta, bool absolute = false, int absValue = 0);

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    HINSTANCE      hInst_ = nullptr;
    HWND           hwnd_ = nullptr;
    PopupCallbacks callbacks_;

    UINT         dpi_ = 96;
    ThemePalette theme_{};
    HFONT        fontTitle_ = nullptr;
    HFONT        fontBody_ = nullptr;
    HFONT        fontSmall_ = nullptr;
    HFONT        fontValue_ = nullptr;

    HDC          memDc_ = nullptr;
    HBITMAP      memBmp_ = nullptr;
    uint32_t*    memPixels_ = nullptr;
    int          memW_ = 0;
    int          memH_ = 0;
    bool         acrylicActive_ = false;

    std::vector<MonitorInfo> monitors_;
    AppConfig                cfg_;
    std::vector<ControlItem> items_;

    int          hoveredIndex_ = -1;
    int          focusedIndex_ = -1;
    int          draggingIndex_ = -1;
    bool         mouseTracking_ = false;
    bool         suppressHideOnDeactivate_ = false;
    uint64_t     lastHideTickMs_ = 0;
};

} // namespace bm
