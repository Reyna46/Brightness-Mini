#include "ui/popup_window.h"
#include "core/brightness_math.h"
#include "monitor/color_temp_engine.h"

#include <algorithm>
#include <cmath>

namespace bm {

namespace {
constexpr int kBasePopupWidth = 340;
} // namespace

PopupWindow::~PopupWindow() {
    Destroy();
}

void PopupWindow::Initialize(HINSTANCE hInst, PopupCallbacks callbacks) {
    hInst_ = hInst;
    callbacks_ = std::move(callbacks);
    theme_ = BuildThemePalette(IsAppsDarkMode());
}

void PopupWindow::Destroy() noexcept {
    ReleaseBackBuffer();
    ReleaseFonts();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

bool PopupWindow::EnsureWindowCreated() {
    if (hwnd_) return true;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kPopupWindowClass;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kPopupWindowClass,
        L"Brightness Mini",
        WS_POPUP | WS_CLIPCHILDREN,
        0, 0, kBasePopupWidth, 260,
        nullptr, nullptr, hInst_, this);

    if (!hwnd_) return false;
    dpi_ = GetEffectiveDpi(hwnd_);
    theme_ = BuildThemePalette(IsAppsDarkMode());
    acrylicActive_ = ApplyPopupBackdrop(hwnd_, theme_.dark, cfg_.enableTransparency && !cfg_.ecoMode);
    return true;
}

void PopupWindow::EnsureFonts() {
    if (fontTitle_) return;
    fontTitle_ = CreateUiFont(dpi_, 10, FW_SEMIBOLD);
    fontBody_  = CreateUiFont(dpi_, 9,  FW_NORMAL);
    fontSmall_ = CreateUiFont(dpi_, 8,  FW_NORMAL);
    fontValue_ = CreateUiFont(dpi_, 9,  FW_SEMIBOLD);
}

void PopupWindow::ReleaseFonts() noexcept {
    if (fontTitle_) { DeleteObject(fontTitle_); fontTitle_ = nullptr; }
    if (fontBody_)  { DeleteObject(fontBody_);  fontBody_  = nullptr; }
    if (fontSmall_) { DeleteObject(fontSmall_); fontSmall_ = nullptr; }
    if (fontValue_) { DeleteObject(fontValue_); fontValue_ = nullptr; }
}

void PopupWindow::ReleaseBackBuffer() noexcept {
    if (memBmp_) { DeleteObject(memBmp_); memBmp_ = nullptr; }
    if (memDc_)  { DeleteDC(memDc_);      memDc_  = nullptr; }
    memPixels_ = nullptr;
    memW_ = 0;
    memH_ = 0;
}

bool PopupWindow::IsVisible() const noexcept {
    return hwnd_ != nullptr && IsWindowVisible(hwnd_) != FALSE;
}

void PopupWindow::Toggle(const RECT* anchorRect, const std::vector<MonitorInfo>& monitors, const AppConfig& cfg) {
    if (IsVisible()) {
        Hide();
        return;
    }
    // Avoid immediate re-open when user clicks tray icon to dismiss popup
    if (GetTickCount64() - lastHideTickMs_ < 300) {
        return;
    }
    Show(anchorRect, monitors, cfg);
}

void PopupWindow::Show(const RECT* anchorRect, const std::vector<MonitorInfo>& monitors, const AppConfig& cfg) {
    monitors_ = monitors;
    cfg_ = cfg;

    if (!EnsureWindowCreated()) return;

    dpi_ = GetEffectiveDpi(hwnd_);
    theme_ = BuildThemePalette(IsAppsDarkMode());
    acrylicActive_ = ApplyPopupBackdrop(hwnd_, theme_.dark, cfg_.enableTransparency && !cfg_.ecoMode);
    ReleaseFonts();
    EnsureFonts();

    int w = 0, h = 0;
    RecalculateLayout(w, h);
    PositionNearAnchor(anchorRect, w, h);

    hoveredIndex_ = -1;
    draggingIndex_ = -1;
    focusedIndex_ = -1;
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].kind == ControlKind::MasterSlider || items_[i].kind == ControlKind::MonitorSlider) {
            focusedIndex_ = static_cast<int>(i);
            break;
        }
    }

    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
    Repaint();
}

void PopupWindow::Hide() noexcept {
    if (!hwnd_) return;
    if (draggingIndex_ >= 0) {
        ReleaseCapture();
        draggingIndex_ = -1;
    }
    HWND h = hwnd_;
    hwnd_ = nullptr;
    DestroyWindow(h);
    lastHideTickMs_ = GetTickCount64();
    // Free offscreen GDI bitmap, fonts, and DWM surface immediately; hint OS to trim cold UI pages
    ReleaseBackBuffer();
    ReleaseFonts();
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
}

void PopupWindow::UpdateData(const std::vector<MonitorInfo>& monitors, const AppConfig& cfg) {
    size_t prevVisible = 0;
    for (const auto& m : monitors_) if (!m.hidden) ++prevVisible;
    size_t nextVisible = 0;
    for (const auto& m : monitors) if (!m.hidden) ++nextVisible;
    const bool prevDimMode = cfg_.enableSoftwareDimming;
    const bool prevTrans = cfg_.enableTransparency && !cfg_.ecoMode;
    monitors_ = monitors;
    cfg_ = cfg;

    if (!IsVisible()) return;

    const bool nextTrans = cfg_.enableTransparency && !cfg_.ecoMode;
    if (prevTrans != nextTrans) {
        acrylicActive_ = ApplyPopupBackdrop(hwnd_, theme_.dark, nextTrans);
    }

    if (prevVisible != nextVisible || prevDimMode != cfg_.enableSoftwareDimming) {
        int w = 0, h = 0;
        RecalculateLayout(w, h);
        RECT cur{};
        GetWindowRect(hwnd_, &cur);
        // Keep bottom-aligned to previous bottom edge so popup grows upward cleanly above taskbar
        const int newTop = cur.bottom - h;
        SetWindowPos(hwnd_, HWND_TOPMOST, cur.left, std::max(8, newTop), w, h, SWP_NOACTIVATE);
    } else {
        int w = 0, h = 0;
        RecalculateLayout(w, h);
    }
    Repaint();
}

void PopupWindow::RefreshTheme() {
    theme_ = BuildThemePalette(IsAppsDarkMode());
    if (hwnd_) {
        acrylicActive_ = ApplyPopupBackdrop(hwnd_, theme_.dark, cfg_.enableTransparency && !cfg_.ecoMode);
        if (IsVisible()) {
            Repaint();
        }
    }
}

void PopupWindow::RecalculateLayout(int& outWidth, int& outHeight) {
    auto S = [&](int px) { return ScaleDpi(px, dpi_); };

    items_.clear();
    const int pad = S(14);
    const int width = S(kBasePopupWidth);
    const int innerW = width - pad * 2;
    int y = pad;

    // 1. Header row (28px)
    const int headerH = S(28);
    const int btnH = S(26);
    const int centerBtnW = S(96);
    const int refreshBtnW = S(54);
    const int gap = S(6);

    ControlItem centerBtn{};
    centerBtn.kind = ControlKind::HeaderControlCenter;
    centerBtn.hitRect = { width - pad - centerBtnW, y, width - pad, y + btnH };

    ControlItem refreshBtn{};
    refreshBtn.kind = ControlKind::HeaderRefresh;
    refreshBtn.hitRect = { centerBtn.hitRect.left - gap - refreshBtnW, y, centerBtn.hitRect.left - gap, y + btnH };

    items_.push_back(refreshBtn);
    items_.push_back(centerBtn);
    y += headerH + S(10);

    // 2. Master brightness card (always shown so user has single-drag control over all monitors)
    const int cardPadX = S(12);
    const int cardPadY = S(10);
    const int labelH = S(18);
    const int sliderH = S(24);
    const int masterCardH = cardPadY * 2 + labelH + S(4) + sliderH;

    {
        ControlItem master{};
        master.kind = ControlKind::MasterSlider;
        master.monitorIndex = -1;
        const int trackY = y + cardPadY + labelH + S(4);
        master.trackRect = { pad + cardPadX, trackY, width - pad - cardPadX, trackY + sliderH };
        master.hitRect = master.trackRect;
        items_.push_back(master);
    }
    y += masterCardH + S(8);

    // 3. Individual monitor rows (excluding hidden monitors)
    size_t visibleCount = 0;
    for (const auto& m : monitors_) {
        if (!m.hidden) ++visibleCount;
    }

    if (visibleCount > 0) {
        for (size_t i = 0; i < monitors_.size(); ++i) {
            const auto& m = monitors_[i];
            if (m.hidden) continue;
            const bool showExtraDim = cfg_.enableSoftwareDimming && m.hardwareSupported;
            const int rowH = cardPadY * 2 + labelH + S(4) + sliderH +
                             (showExtraDim ? (S(6) + S(16) + S(2) + S(20)) : 0);

            ControlItem monSlider{};
            monSlider.kind = ControlKind::MonitorSlider;
            monSlider.monitorIndex = static_cast<int>(i);
            const int trackY = y + cardPadY + labelH + S(4);
            monSlider.trackRect = { pad + cardPadX, trackY, width - pad - cardPadX, trackY + sliderH };
            monSlider.hitRect = monSlider.trackRect;
            items_.push_back(monSlider);

            if (showExtraDim) {
                ControlItem dimSlider{};
                dimSlider.kind = ControlKind::MonitorDimSlider;
                dimSlider.monitorIndex = static_cast<int>(i);
                const int dimTrackY = trackY + sliderH + S(6) + S(16) + S(2);
                dimSlider.trackRect = { pad + cardPadX, dimTrackY, width - pad - cardPadX, dimTrackY + S(20) };
                dimSlider.hitRect = dimSlider.trackRect;
                items_.push_back(dimSlider);
            }

            y += rowH + S(8);
        }
    } else {
        y += S(48) + S(8);
    }

    // 3b. Warmth (f.lux) Color Temperature card
    {
        const int fluxCardH = cardPadY * 2 + labelH + S(4) + sliderH;
        const int autoW = S(42);
        const int kLblW = S(62);

        ControlItem autoBtn{};
        autoBtn.kind = ControlKind::FluxAutoToggle;
        const int autoRight = width - pad - cardPadX - kLblW - S(6);
        autoBtn.hitRect = { autoRight - autoW, y + cardPadY, autoRight, y + cardPadY + S(18) };
        items_.push_back(autoBtn);

        ControlItem fluxSlider{};
        fluxSlider.kind = ControlKind::FluxSlider;
        const int trackY = y + cardPadY + labelH + S(4);
        fluxSlider.trackRect = { pad + cardPadX, trackY, width - pad - cardPadX, trackY + sliderH };
        fluxSlider.hitRect = fluxSlider.trackRect;
        items_.push_back(fluxSlider);

        y += fluxCardH + S(8);
    }

    // 4. Presets row (Night / Read / Work / Game / Day)
    const int presetH = S(30);
    const int presetGap = S(5);
    const int presetW = (innerW - presetGap * 4) / 5;
    const ControlKind presetKinds[5] = {
        ControlKind::PresetNight,
        ControlKind::PresetReading,
        ControlKind::PresetWork,
        ControlKind::PresetGaming,
        ControlKind::PresetDay
    };
    for (int i = 0; i < 5; ++i) {
        ControlItem btn{};
        btn.kind = presetKinds[i];
        const int left = pad + i * (presetW + presetGap);
        const int right = (i == 4) ? (width - pad) : (left + presetW);
        btn.hitRect = { left, y, right, y + presetH };
        items_.push_back(btn);
    }
    y += presetH + S(10);

    // 5. Footer row: Startup toggle + Extra Dim toggle + Screen Off (and Reset Dim when active)
    y += S(1) + S(10);
    const int footerH = S(28);

    bool anySoftwareDimActive = false;
    for (const auto& m : monitors_) {
        if ((cfg_.enableSoftwareDimming && m.softwareDim > 0) ||
            (m.method == ControlMethod::SoftwareOnly && m.brightness < 100)) {
            anySoftwareDimActive = true;
            break;
        }
    }

    if (anySoftwareDimActive) {
        const int startupW = S(76);
        ControlItem startupBtn{};
        startupBtn.kind = ControlKind::FooterStartup;
        startupBtn.hitRect = { pad, y, pad + startupW, y + footerH };
        items_.push_back(startupBtn);

        const int offW = S(46);
        ControlItem offBtn{};
        offBtn.kind = ControlKind::FooterMonitorsOff;
        offBtn.hitRect = { width - pad - offW, y, width - pad, y + footerH };
        items_.push_back(offBtn);

        const int recW = S(76);
        ControlItem recBtn{};
        recBtn.kind = ControlKind::FooterRecover;
        recBtn.hitRect = { offBtn.hitRect.left - S(5) - recW, y, offBtn.hitRect.left - S(5), y + footerH };
        items_.push_back(recBtn);

        const int dimW = S(86);
        ControlItem dimBtn{};
        dimBtn.kind = ControlKind::FooterExtraDim;
        dimBtn.hitRect = { recBtn.hitRect.left - S(5) - dimW, y, recBtn.hitRect.left - S(5), y + footerH };
        items_.push_back(dimBtn);
    } else {
        const int startupW = S(96);
        ControlItem startupBtn{};
        startupBtn.kind = ControlKind::FooterStartup;
        startupBtn.hitRect = { pad, y, pad + startupW, y + footerH };
        items_.push_back(startupBtn);

        const int offW = S(78);
        ControlItem offBtn{};
        offBtn.kind = ControlKind::FooterMonitorsOff;
        offBtn.hitRect = { width - pad - offW, y, width - pad, y + footerH };
        items_.push_back(offBtn);

        const int dimW = S(100);
        ControlItem dimBtn{};
        dimBtn.kind = ControlKind::FooterExtraDim;
        dimBtn.hitRect = { offBtn.hitRect.left - S(6) - dimW, y, offBtn.hitRect.left - S(6), y + footerH };
        items_.push_back(dimBtn);
    }

    y += footerH + pad;
    outWidth = width;
    outHeight = y;
}

void PopupWindow::PositionNearAnchor(const RECT* anchorRect, int width, int height) {
    POINT refPt{};
    if (anchorRect && (anchorRect->right > anchorRect->left)) {
        refPt.x = (anchorRect->left + anchorRect->right) / 2;
        refPt.y = (anchorRect->top + anchorRect->bottom) / 2;
    } else {
        GetCursorPos(&refPt);
    }

    HMONITOR hMon = MonitorFromPoint(refPt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(hMon, &mi);
    const RECT work = mi.rcWork;
    const int margin = ScaleDpi(12, dpi_);

    int x = refPt.x - width / 2;
    int y = work.bottom - height - margin;

    if (anchorRect && (anchorRect->bottom > anchorRect->top)) {
        // Place above taskbar if anchor is near bottom, below if near top, else beside
        if (anchorRect->top >= work.bottom - ScaleDpi(8, dpi_)) {
            y = work.bottom - height - margin;
        } else if (anchorRect->bottom <= work.top + ScaleDpi(8, dpi_)) {
            y = work.top + margin;
        } else if (anchorRect->left >= work.right - ScaleDpi(8, dpi_)) {
            x = work.right - width - margin;
            y = refPt.y - height / 2;
        } else if (anchorRect->right <= work.left + ScaleDpi(8, dpi_)) {
            x = work.left + margin;
            y = refPt.y - height / 2;
        }
    }

    // Clamp cleanly inside work area
    x = std::clamp(x, static_cast<int>(work.left) + margin, static_cast<int>(work.right) - width - margin);
    y = std::clamp(y, static_cast<int>(work.top) + margin, static_cast<int>(work.bottom) - height - margin);

    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE);
}

void PopupWindow::Repaint() {
    if (hwnd_ && IsWindowVisible(hwnd_)) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void PopupWindow::DrawRoundedRect(HDC hdc, const RECT& rc, int radius, COLORREF fill, COLORREF border) const {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldBr = SelectObject(hdc, br);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(br);
    DeleteObject(pen);
}

void PopupWindow::DrawSunGlyph(HDC hdc, int cx, int cy, int r, COLORREF color) const {
    const int coreR = std::max(2, r * 45 / 100);
    HBRUSH br = CreateSolidBrush(color);
    HPEN pen = CreatePen(PS_SOLID, std::max(1, ScaleDpi(2, dpi_)), color);
    HGDIOBJ oldBr = SelectObject(hdc, br);
    HGDIOBJ oldPen = SelectObject(hdc, pen);

    Ellipse(hdc, cx - coreR, cy - coreR, cx + coreR + 1, cy + coreR + 1);

    const float rIn = static_cast<float>(r) * 0.68f;
    const float rOut = static_cast<float>(r);
    for (int i = 0; i < 8; ++i) {
        const float ang = static_cast<float>(i) * 0.78539816f;
        const int x1 = cx + static_cast<int>(std::lround(std::cos(ang) * rIn));
        const int y1 = cy + static_cast<int>(std::lround(std::sin(ang) * rIn));
        const int x2 = cx + static_cast<int>(std::lround(std::cos(ang) * rOut));
        const int y2 = cy + static_cast<int>(std::lround(std::sin(ang) * rOut));
        MoveToEx(hdc, x1, y1, nullptr);
        LineTo(hdc, x2, y2);
    }

    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(br);
    DeleteObject(pen);
}

void PopupWindow::DrawSlider(HDC hdc, const ControlItem& item, int value, int maxVal, bool hovered, bool focused, bool isDimSlider) const {
    auto S = [&](int px) { return ScaleDpi(px, dpi_); };

    const int thumbR = isDimSlider ? S(7) : S(9);
    const int trackH = isDimSlider ? S(4) : S(5);
    const int trackLeft = item.trackRect.left + thumbR;
    const int trackRight = item.trackRect.right - thumbR;
    const int trackSpan = std::max(1, trackRight - trackLeft);
    const int cy = (item.trackRect.top + item.trackRect.bottom) / 2;

    const int clamped = std::clamp(value, 0, maxVal);
    const int thumbX = trackLeft + MulDiv(clamped, trackSpan, std::max(1, maxVal));

    // Focus outline
    if (focused) {
        RECT focusRc = item.trackRect;
        InflateRect(&focusRc, S(2), S(1));
        HPEN fPen = CreatePen(PS_DOT, 1, theme_.focusRing);
        HGDIOBJ oldPen = SelectObject(hdc, fPen);
        HGDIOBJ oldBr = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        RoundRect(hdc, focusRc.left, focusRc.top, focusRc.right, focusRc.bottom, S(6), S(6));
        SelectObject(hdc, oldPen);
        SelectObject(hdc, oldBr);
        DeleteObject(fPen);
    }

    // Track background
    RECT bgTrack{ trackLeft, cy - trackH / 2, trackRight, cy + (trackH + 1) / 2 };
    DrawRoundedRect(hdc, bgTrack, trackH, theme_.trackBg, theme_.trackBg);

    // Filled track
    const COLORREF fillColor = isDimSlider ? theme_.warningText : (hovered ? theme_.accentHover : theme_.accent);
    if (thumbX > trackLeft) {
        RECT activeTrack{ trackLeft, bgTrack.top, thumbX, bgTrack.bottom };
        DrawRoundedRect(hdc, activeTrack, trackH, fillColor, fillColor);
    }

    // Outer thumb ring
    HBRUSH outerBr = CreateSolidBrush(theme_.thumbBg);
    HPEN outerPen = CreatePen(PS_SOLID, 1, hovered ? fillColor : theme_.thumbBorder);
    HGDIOBJ oldBr = SelectObject(hdc, outerBr);
    HGDIOBJ oldPen = SelectObject(hdc, outerPen);
    Ellipse(hdc, thumbX - thumbR, cy - thumbR, thumbX + thumbR + 1, cy + thumbR + 1);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(outerBr);
    DeleteObject(outerPen);

    // Inner accent dot (Windows 11 Fluent slider style)
    const int innerR = std::max(2, hovered ? (thumbR * 58 / 100) : (thumbR * 46 / 100));
    HBRUSH inBr = CreateSolidBrush(fillColor);
    HPEN inPen = CreatePen(PS_SOLID, 1, fillColor);
    oldBr = SelectObject(hdc, inBr);
    oldPen = SelectObject(hdc, inPen);
    Ellipse(hdc, thumbX - innerR, cy - innerR, thumbX + innerR + 1, cy + innerR + 1);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(inBr);
    DeleteObject(inPen);
}

void PopupWindow::PaintContent(HDC hdc, int width, int height) {
    EnsureFonts();
    auto S = [&](int px) { return ScaleDpi(px, dpi_); };

    RECT fullRc{ 0, 0, width, height };
    HBRUSH bgBr = CreateSolidBrush(theme_.bg);
    FillRect(hdc, &fullRc, bgBr);
    DeleteObject(bgBr);

    SetBkMode(hdc, TRANSPARENT);
    const int pad = S(14);
    const int cardPadX = S(12);
    const int cardPadY = S(10);
    const int labelH = S(18);
    const int sliderH = S(24);
    const int cardRadius = S(8);
    const int btnRadius = S(6);

    // 1. Header
    DrawSunGlyph(hdc, pad + S(9), pad + S(13), S(7), theme_.accent);
    SelectObject(hdc, fontTitle_);
    SetTextColor(hdc, theme_.textPrimary);
    RECT titleRc{ pad + S(24), pad, width - pad - S(138), pad + S(26) };
    DrawTextW(hdc, L"Brightness Mini", -1, &titleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    // Header buttons
    for (size_t i = 0; i < items_.size(); ++i) {
        const auto& it = items_[i];
        if (it.kind != ControlKind::HeaderRefresh && it.kind != ControlKind::HeaderControlCenter) continue;
        const bool hov = (static_cast<int>(i) == hoveredIndex_);
        const bool foc = (static_cast<int>(i) == focusedIndex_);
        DrawRoundedRect(hdc, it.hitRect, btnRadius,
                        hov ? theme_.buttonHover : theme_.buttonBg,
                        foc ? theme_.accent : theme_.cardBorder);
        SelectObject(hdc, fontSmall_);
        SetTextColor(hdc, theme_.textPrimary);
        RECT tr = it.hitRect;
        DrawTextW(hdc, it.kind == ControlKind::HeaderRefresh ? L"Refresh" : L"Control Center",
                  -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // Compute current master value (over visible monitors)
    std::vector<int> brVals;
    brVals.reserve(monitors_.size());
    for (const auto& m : monitors_) {
        if (!m.hidden) brVals.push_back(m.brightness);
    }
    const int masterVal = ComputeMasterBrightness(brVals);

    // 2. Master Slider Card
    int y = pad + S(28) + S(10);
    const int masterCardH = cardPadY * 2 + labelH + S(4) + sliderH;
    RECT masterCard{ pad, y, width - pad, y + masterCardH };
    DrawRoundedRect(hdc, masterCard, cardRadius, theme_.cardBg, theme_.cardBorder);

    SelectObject(hdc, fontValue_);
    SetTextColor(hdc, theme_.textPrimary);
    RECT masterLbl{ pad + cardPadX, y + cardPadY, width - pad - cardPadX - S(46), y + cardPadY + labelH };
    wchar_t masterTitle[48]{};
    if (brVals.size() > 1) {
        wsprintfW(masterTitle, L"All Displays (%u)", static_cast<unsigned>(brVals.size()));
    } else {
        lstrcpynW(masterTitle, L"Master Brightness", ARRAYSIZE(masterTitle));
    }
    DrawTextW(hdc, masterTitle, -1, &masterLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    wchar_t pctBuf[16]{};
    wsprintfW(pctBuf, L"%d%%", masterVal);
    RECT masterPct{ width - pad - cardPadX - S(44), y + cardPadY, width - pad - cardPadX, y + cardPadY + labelH };
    SetTextColor(hdc, theme_.accent);
    DrawTextW(hdc, pctBuf, -1, &masterPct, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].kind == ControlKind::MasterSlider) {
            DrawSlider(hdc, items_[i], masterVal, 100,
                       static_cast<int>(i) == hoveredIndex_ || static_cast<int>(i) == draggingIndex_,
                       static_cast<int>(i) == focusedIndex_, false);
            break;
        }
    }
    y += masterCardH + S(8);

    // 3. Individual Monitor Cards (excluding hidden monitors)
    if (brVals.empty()) {
        RECT emptyCard{ pad, y, width - pad, y + S(48) };
        DrawRoundedRect(hdc, emptyCard, cardRadius, theme_.cardBg, theme_.cardBorder);
        SelectObject(hdc, fontBody_);
        SetTextColor(hdc, theme_.textSecondary);
        const wchar_t* emptyMsg = monitors_.empty()
            ? L"Detecting displays..."
            : L"All displays hidden (configure in Settings)";
        DrawTextW(hdc, emptyMsg, -1, &emptyCard, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        y += S(48) + S(8);
    } else {
        for (size_t mi = 0; mi < monitors_.size(); ++mi) {
            const auto& m = monitors_[mi];
            if (m.hidden) continue;
            const bool showExtraDim = cfg_.enableSoftwareDimming && m.hardwareSupported;
            const int rowH = cardPadY * 2 + labelH + S(4) + sliderH +
                             (showExtraDim ? (S(6) + S(16) + S(2) + S(20)) : 0);

            RECT cardRc{ pad, y, width - pad, y + rowH };
            DrawRoundedRect(hdc, cardRc, cardRadius, theme_.cardBg, theme_.cardBorder);

            // Capability badge pill
            const wchar_t* badgeTxt = ControlMethodLabel(m.method);
            SelectObject(hdc, fontSmall_);
            SIZE badgeSz{};
            GetTextExtentPoint32W(hdc, badgeTxt, lstrlenW(badgeTxt), &badgeSz);
            const int badgeW = badgeSz.cx + S(10);
            const int badgeH = S(16);
            const int pctW = S(38);
            const int badgeRight = width - pad - cardPadX - pctW - S(6);
            RECT badgeRc{ badgeRight - badgeW, y + cardPadY + S(1), badgeRight, y + cardPadY + S(1) + badgeH };
            DrawRoundedRect(hdc, badgeRc, S(4),
                            m.hasError ? theme_.warningBg : theme_.badgeBg,
                            m.hasError ? theme_.warningText : theme_.cardBorder);
            SetTextColor(hdc, m.hasError ? theme_.warningText : theme_.badgeText);
            DrawTextW(hdc, badgeTxt, -1, &badgeRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            // Custom or EDID friendly monitor name
            SelectObject(hdc, fontBody_);
            SetTextColor(hdc, theme_.textPrimary);
            RECT nameRc{ pad + cardPadX, y + cardPadY, badgeRc.left - S(6), y + cardPadY + labelH };
            DrawTextW(hdc, m.DisplayTitle().c_str(), -1, &nameRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            // Percentage readout
            SelectObject(hdc, fontValue_);
            SetTextColor(hdc, theme_.textPrimary);
            wsprintfW(pctBuf, L"%d%%", m.brightness);
            RECT pctRc{ width - pad - cardPadX - pctW, y + cardPadY, width - pad - cardPadX, y + cardPadY + labelH };
            DrawTextW(hdc, pctBuf, -1, &pctRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            // Find monitor slider & optional extra dim slider
            for (size_t i = 0; i < items_.size(); ++i) {
                const auto& it = items_[i];
                if (it.monitorIndex != static_cast<int>(mi)) continue;
                const bool hov = (static_cast<int>(i) == hoveredIndex_ || static_cast<int>(i) == draggingIndex_);
                const bool foc = (static_cast<int>(i) == focusedIndex_);
                if (it.kind == ControlKind::MonitorSlider) {
                    DrawSlider(hdc, it, m.brightness, 100, hov, foc, false);
                } else if (it.kind == ControlKind::MonitorDimSlider) {
                    SelectObject(hdc, fontSmall_);
                    SetTextColor(hdc, theme_.textSecondary);
                    const int dimLblY = it.trackRect.top - S(18);
                    RECT dimLbl{ pad + cardPadX, dimLblY, width - pad - cardPadX - S(42), dimLblY + S(16) };
                    DrawTextW(hdc, L"Extra software dim", -1, &dimLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

                    wsprintfW(pctBuf, L"-%d%%", m.softwareDim);
                    RECT dimPct{ width - pad - cardPadX - S(42), dimLblY, width - pad - cardPadX, dimLblY + S(16) };
                    SetTextColor(hdc, m.softwareDim > 0 ? theme_.warningText : theme_.textSecondary);
                    DrawTextW(hdc, pctBuf, -1, &dimPct, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

                    DrawSlider(hdc, it, m.softwareDim, kMaxSoftwareDimPercent, hov, foc, true);
                }
            }

            y += rowH + S(8);
        }
    }

    // 3b. Warmth (f.lux) Card
    {
        const int fluxCardH = cardPadY * 2 + labelH + S(4) + sliderH;
        RECT fluxCard{ pad, y, width - pad, y + fluxCardH };
        DrawRoundedRect(hdc, fluxCard, cardRadius, theme_.cardBg, theme_.cardBorder);

        const int activeK = cfg_.flux.enabled ? ClampKelvin(cfg_.flux.kelvin) : kKelvinDaylight;
        const int warmthStep = (kKelvinDaylight - activeK) / 100; // 0 (6500K off) .. 46 (1900K max warm)

        SelectObject(hdc, fontBody_);
        SetTextColor(hdc, theme_.textPrimary);
        RECT fluxLbl{ pad + cardPadX, y + cardPadY, width - pad - cardPadX - S(116), y + cardPadY + labelH };
        DrawTextW(hdc, L"Warmth (f.lux)", -1, &fluxLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        // Auto Sunset/Sunrise pill
        for (size_t i = 0; i < items_.size(); ++i) {
            if (items_[i].kind == ControlKind::FluxAutoToggle) {
                const bool hov = (static_cast<int>(i) == hoveredIndex_);
                const bool foc = (static_cast<int>(i) == focusedIndex_);
                const COLORREF fill = cfg_.flux.autoSchedule ? theme_.accent : (hov ? theme_.buttonHover : theme_.buttonBg);
                DrawRoundedRect(hdc, items_[i].hitRect, S(4), fill,
                                foc ? theme_.focusRing : (cfg_.flux.autoSchedule ? theme_.accent : theme_.cardBorder));
                SelectObject(hdc, fontSmall_);
                SetTextColor(hdc, cfg_.flux.autoSchedule ? theme_.accentText : theme_.textSecondary);
                RECT tr = items_[i].hitRect;
                DrawTextW(hdc, L"Auto", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                break;
            }
        }

        // Kelvin readout
        wchar_t kBuf[24]{};
        if (cfg_.flux.enabled && activeK < kKelvinDaylight) {
            wsprintfW(kBuf, L"%dK", activeK);
        } else {
            lstrcpynW(kBuf, L"Off", ARRAYSIZE(kBuf));
        }
        SelectObject(hdc, fontValue_);
        SetTextColor(hdc, (cfg_.flux.enabled && activeK < kKelvinDaylight) ? theme_.warningText : theme_.textSecondary);
        RECT kRc{ width - pad - cardPadX - S(60), y + cardPadY, width - pad - cardPadX, y + cardPadY + labelH };
        DrawTextW(hdc, kBuf, -1, &kRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        for (size_t i = 0; i < items_.size(); ++i) {
            if (items_[i].kind == ControlKind::FluxSlider) {
                DrawSlider(hdc, items_[i], warmthStep, 46,
                           static_cast<int>(i) == hoveredIndex_ || static_cast<int>(i) == draggingIndex_,
                           static_cast<int>(i) == focusedIndex_, true);
                break;
            }
        }
        y += fluxCardH + S(8);
    }

    // 4. Preset buttons (Night / Read / Work / Game / Day)
    const wchar_t* presetNames[5] = { L"Night", L"Read", L"Work", L"Game", L"Day" };
    const int presetVals[5] = {
        cfg_.presets.night, cfg_.presets.reading, cfg_.presets.work, cfg_.presets.gaming, cfg_.presets.day
    };
    for (size_t i = 0; i < items_.size(); ++i) {
        const auto& it = items_[i];
        int pIdx = -1;
        if (it.kind == ControlKind::PresetNight) pIdx = 0;
        else if (it.kind == ControlKind::PresetReading) pIdx = 1;
        else if (it.kind == ControlKind::PresetWork) pIdx = 2;
        else if (it.kind == ControlKind::PresetGaming) pIdx = 3;
        else if (it.kind == ControlKind::PresetDay) pIdx = 4;
        if (pIdx < 0) continue;

        const bool isActive = (masterVal == presetVals[pIdx]);
        const bool hov = (static_cast<int>(i) == hoveredIndex_);
        const bool foc = (static_cast<int>(i) == focusedIndex_);

        const COLORREF fill = isActive ? theme_.accent : (hov ? theme_.buttonHover : theme_.buttonBg);
        const COLORREF border = foc ? theme_.focusRing : (isActive ? theme_.accent : theme_.cardBorder);
        DrawRoundedRect(hdc, it.hitRect, btnRadius, fill, border);

        SelectObject(hdc, isActive ? fontValue_ : fontSmall_);
        SetTextColor(hdc, isActive ? theme_.accentText : theme_.textPrimary);
        RECT tr = it.hitRect;
        DrawTextW(hdc, presetNames[pIdx], -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // 5. Divider + Footer row
    const int divY = y + S(30) + S(10);
    HPEN divPen = CreatePen(PS_SOLID, 1, theme_.divider);
    HGDIOBJ oldPen = SelectObject(hdc, divPen);
    MoveToEx(hdc, pad, divY, nullptr);
    LineTo(hdc, width - pad, divY);
    SelectObject(hdc, oldPen);
    DeleteObject(divPen);

    for (size_t i = 0; i < items_.size(); ++i) {
        const auto& it = items_[i];
        const bool hov = (static_cast<int>(i) == hoveredIndex_);
        const bool foc = (static_cast<int>(i) == focusedIndex_);

        if (it.kind == ControlKind::FooterStartup) {
            DrawRoundedRect(hdc, it.hitRect, btnRadius,
                            hov ? theme_.buttonHover : theme_.bg,
                            foc ? theme_.accent : theme_.bg);
            const int boxSz = S(14);
            const int bx = it.hitRect.left + S(4);
            const int by = (it.hitRect.top + it.hitRect.bottom - boxSz) / 2;
            RECT boxRc{ bx, by, bx + boxSz, by + boxSz };
            DrawRoundedRect(hdc, boxRc, S(3),
                            cfg_.runAtStartup ? theme_.accent : theme_.cardBg,
                            cfg_.runAtStartup ? theme_.accent : theme_.textSecondary);
            if (cfg_.runAtStartup) {
                HPEN chkPen = CreatePen(PS_SOLID, std::max(1, S(2)), theme_.accentText);
                HGDIOBJ op = SelectObject(hdc, chkPen);
                MoveToEx(hdc, bx + S(3), by + S(7), nullptr);
                LineTo(hdc, bx + S(6), by + S(10));
                LineTo(hdc, bx + S(11), by + S(4));
                SelectObject(hdc, op);
                DeleteObject(chkPen);
            }
            SelectObject(hdc, fontSmall_);
            SetTextColor(hdc, theme_.textSecondary);
            RECT lblRc{ bx + boxSz + S(6), it.hitRect.top, it.hitRect.right, it.hitRect.bottom };
            DrawTextW(hdc, L"Startup", -1, &lblRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        } else if (it.kind == ControlKind::FooterExtraDim) {
            const COLORREF fill = cfg_.enableSoftwareDimming ? theme_.buttonActive : (hov ? theme_.buttonHover : theme_.buttonBg);
            DrawRoundedRect(hdc, it.hitRect, btnRadius, fill,
                            foc ? theme_.focusRing : (cfg_.enableSoftwareDimming ? theme_.accent : theme_.cardBorder));
            SelectObject(hdc, fontSmall_);
            SetTextColor(hdc, cfg_.enableSoftwareDimming ? theme_.accent : theme_.textSecondary);
            RECT tr = it.hitRect;
            DrawTextW(hdc, cfg_.enableSoftwareDimming ? L"Extra Dim: On" : L"Extra Dim",
                      -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (it.kind == ControlKind::FooterMonitorsOff) {
            DrawRoundedRect(hdc, it.hitRect, btnRadius,
                            hov ? theme_.buttonHover : theme_.buttonBg,
                            foc ? theme_.focusRing : theme_.cardBorder);
            SelectObject(hdc, fontSmall_);
            SetTextColor(hdc, theme_.textPrimary);
            RECT tr = it.hitRect;
            const int bw = it.hitRect.right - it.hitRect.left;
            DrawTextW(hdc, bw < S(60) ? L"Off" : L"Screen Off", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (it.kind == ControlKind::FooterRecover) {
            DrawRoundedRect(hdc, it.hitRect, btnRadius, theme_.warningBg,
                            foc ? theme_.focusRing : theme_.warningText);
            SelectObject(hdc, fontSmall_);
            SetTextColor(hdc, theme_.warningText);
            RECT tr = it.hitRect;
            DrawTextW(hdc, L"Reset Dim", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
}

int PopupWindow::HitTest(POINT pt) const noexcept {
    for (size_t i = 0; i < items_.size(); ++i) {
        if (PtInRect(&items_[i].hitRect, pt)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int PopupWindow::SliderValueFromX(const ControlItem& item, int x, int maxVal) const noexcept {
    const int thumbR = (item.kind == ControlKind::MonitorDimSlider) ? ScaleDpi(7, dpi_) : ScaleDpi(9, dpi_);
    const int left = item.trackRect.left + thumbR;
    const int right = item.trackRect.right - thumbR;
    if (right <= left) return 0;
    const int clampedX = std::clamp(x, left, right);
    return std::clamp(MulDiv(clampedX - left, maxVal, right - left), 0, maxVal);
}

void PopupWindow::ApplySliderValue(const ControlItem& item, int value) {
    if (item.kind == ControlKind::MasterSlider) {
        const int v = ClampBrightness(value);
        for (auto& m : monitors_) {
            if (!m.hidden && m.controlEnabled && m.syncSelected) {
                m.brightness = ApplyBrightnessLimits(v, m.minBrightness, m.maxBrightness);
            }
        }
        if (callbacks_.onMasterChanged) callbacks_.onMasterChanged(v);
        Repaint();
    } else if (item.kind == ControlKind::MonitorSlider &&
               item.monitorIndex >= 0 && item.monitorIndex < static_cast<int>(monitors_.size())) {
        auto& m = monitors_[item.monitorIndex];
        if (!m.controlEnabled) return;
        const int v = ApplyBrightnessLimits(value, m.minBrightness, m.maxBrightness);
        m.brightness = v;
        if (callbacks_.onMonitorBrightnessChanged) {
            callbacks_.onMonitorBrightnessChanged(m.id, v);
        }
        Repaint();
    } else if (item.kind == ControlKind::MonitorDimSlider &&
               item.monitorIndex >= 0 && item.monitorIndex < static_cast<int>(monitors_.size())) {
        auto& m = monitors_[item.monitorIndex];
        if (!m.controlEnabled) return;
        const int v = ClampSoftwareDim(value);
        m.softwareDim = v;
        if (callbacks_.onMonitorSoftwareDimChanged) {
            callbacks_.onMonitorSoftwareDimChanged(m.id, v);
        }
        Repaint();
    } else if (item.kind == ControlKind::FluxSlider) {
        const int step = std::clamp(value, 0, 46);
        const int kelvin = ClampKelvin(kKelvinDaylight - step * 100);
        const bool enabled = (kelvin < kKelvinDaylight);
        cfg_.flux.enabled = enabled;
        cfg_.flux.kelvin = kelvin;
        if (callbacks_.onFluxChanged) {
            callbacks_.onFluxChanged(enabled, kelvin);
        }
        Repaint();
    }
}

void PopupWindow::ActivateControl(int index) {
    if (index < 0 || index >= static_cast<int>(items_.size())) return;
    const auto kind = items_[index].kind;
    switch (kind) {
        case ControlKind::FluxAutoToggle:
            cfg_.flux.autoSchedule = !cfg_.flux.autoSchedule;
            if (callbacks_.onFluxAutoToggled) callbacks_.onFluxAutoToggled(cfg_.flux.autoSchedule);
            Repaint();
            break;
        case ControlKind::HeaderRefresh:
            if (callbacks_.onRefreshRequested) callbacks_.onRefreshRequested();
            break;
        case ControlKind::HeaderControlCenter:
            suppressHideOnDeactivate_ = true;
            Hide();
            suppressHideOnDeactivate_ = false;
            if (callbacks_.onControlCenterRequested) callbacks_.onControlCenterRequested(0);
            break;
        case ControlKind::PresetNight:
            if (callbacks_.onPresetSelected) callbacks_.onPresetSelected(0);
            break;
        case ControlKind::PresetReading:
            if (callbacks_.onPresetSelected) callbacks_.onPresetSelected(1);
            break;
        case ControlKind::PresetWork:
            if (callbacks_.onPresetSelected) callbacks_.onPresetSelected(2);
            break;
        case ControlKind::PresetGaming:
            if (callbacks_.onPresetSelected) callbacks_.onPresetSelected(3);
            break;
        case ControlKind::PresetDay:
            if (callbacks_.onPresetSelected) callbacks_.onPresetSelected(4);
            break;
        case ControlKind::FooterStartup:
            cfg_.runAtStartup = !cfg_.runAtStartup;
            if (callbacks_.onStartupToggled) callbacks_.onStartupToggled(cfg_.runAtStartup);
            Repaint();
            break;
        case ControlKind::FooterExtraDim:
            cfg_.enableSoftwareDimming = !cfg_.enableSoftwareDimming;
            if (callbacks_.onSoftwareDimToggled) callbacks_.onSoftwareDimToggled(cfg_.enableSoftwareDimming);
            break;
        case ControlKind::FooterMonitorsOff:
            suppressHideOnDeactivate_ = true;
            Hide();
            suppressHideOnDeactivate_ = false;
            if (callbacks_.onTurnOffMonitors) callbacks_.onTurnOffMonitors();
            break;
        case ControlKind::FooterRecover:
            if (callbacks_.onRecoverDimming) callbacks_.onRecoverDimming();
            break;
        default:
            break;
    }
}

void PopupWindow::AdjustFocusedSlider(int delta, bool absolute, int absValue) {
    if (focusedIndex_ < 0 || focusedIndex_ >= static_cast<int>(items_.size())) return;
    const auto& it = items_[focusedIndex_];

    if (it.kind == ControlKind::MasterSlider) {
        std::vector<int> vals;
        for (const auto& m : monitors_) {
            if (!m.hidden) vals.push_back(m.brightness);
        }
        const int cur = ComputeMasterBrightness(vals);
        ApplySliderValue(it, absolute ? absValue : (cur + delta));
    } else if (it.kind == ControlKind::MonitorSlider &&
               it.monitorIndex >= 0 && it.monitorIndex < static_cast<int>(monitors_.size())) {
        const int cur = monitors_[it.monitorIndex].brightness;
        ApplySliderValue(it, absolute ? absValue : (cur + delta));
    } else if (it.kind == ControlKind::MonitorDimSlider &&
               it.monitorIndex >= 0 && it.monitorIndex < static_cast<int>(monitors_.size())) {
        const int cur = monitors_[it.monitorIndex].softwareDim;
        ApplySliderValue(it, absolute ? std::min(absValue, kMaxSoftwareDimPercent) : (cur + delta));
    } else if (it.kind == ControlKind::FluxSlider) {
        const int activeK = cfg_.flux.enabled ? ClampKelvin(cfg_.flux.kelvin) : kKelvinDaylight;
        const int curStep = (kKelvinDaylight - activeK) / 100;
        const int nextStep = absolute ? (absValue > 0 ? 46 : 0) : (curStep + (delta > 0 ? 2 : -2));
        ApplySliderValue(it, std::clamp(nextStep, 0, 46));
    }
}

LRESULT CALLBACK PopupWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    PopupWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<PopupWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<PopupWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->HandleMessage(msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT PopupWindow::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd_, &ps);
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            const int w = rc.right - rc.left;
            const int h = rc.bottom - rc.top;
            if (w > 0 && h > 0) {
                if (!memDc_ || memW_ != w || memH_ != h) {
                    ReleaseBackBuffer();
                    memDc_ = CreateCompatibleDC(hdc);
                    BITMAPINFO bmi{};
                    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                    bmi.bmiHeader.biWidth = w;
                    bmi.bmiHeader.biHeight = -h; // top-down 32-bit BGRA DIB
                    bmi.bmiHeader.biPlanes = 1;
                    bmi.bmiHeader.biBitCount = 32;
                    bmi.bmiHeader.biCompression = BI_RGB;
                    memBmp_ = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS,
                                               reinterpret_cast<void**>(&memPixels_), nullptr, 0);
                    memW_ = w;
                    memH_ = h;
                }
                if (memDc_ && memBmp_) {
                    HGDIOBJ oldBmp = SelectObject(memDc_, memBmp_);
                    PaintContent(memDc_, w, h);

                    // Composite clean premultiplied alpha for Windows 11 DWM Acrylic glass
                    if (acrylicActive_ && memPixels_) {
                        const uint32_t bgKey =
                            (static_cast<uint32_t>(GetRValue(theme_.bg)) << 16) |
                            (static_cast<uint32_t>(GetGValue(theme_.bg)) << 8) |
                            static_cast<uint32_t>(GetBValue(theme_.bg));
                        const uint32_t cardKey =
                            (static_cast<uint32_t>(GetRValue(theme_.cardBg)) << 16) |
                            (static_cast<uint32_t>(GetGValue(theme_.cardBg)) << 8) |
                            static_cast<uint32_t>(GetBValue(theme_.cardBg));
                        constexpr uint32_t kCardAlpha = 212; // Subtle frosted card translucency
                        const uint32_t cardPremul =
                            (kCardAlpha << 24) |
                            (((static_cast<uint32_t>(GetRValue(theme_.cardBg)) * kCardAlpha + 127) / 255) << 16) |
                            (((static_cast<uint32_t>(GetGValue(theme_.cardBg)) * kCardAlpha + 127) / 255) << 8) |
                            ((static_cast<uint32_t>(GetBValue(theme_.cardBg)) * kCardAlpha + 127) / 255);

                        const size_t total = static_cast<size_t>(w) * static_cast<size_t>(h);
                        for (size_t i = 0; i < total; ++i) {
                            const uint32_t rgb = memPixels_[i] & 0x00FFFFFFU;
                            if (rgb == bgKey) {
                                memPixels_[i] = 0x00000000U; // Pure DWM Acrylic backdrop
                            } else if (rgb == cardKey) {
                                memPixels_[i] = cardPremul;  // Frosted semi-translucent card
                            } else {
                                memPixels_[i] = 0xFF000000U | rgb; // Crisp opaque text/sliders/borders
                            }
                        }
                    }

                    BitBlt(hdc, 0, 0, w, h, memDc_, 0, 0, SRCCOPY);
                    SelectObject(memDc_, oldBmp);
                }
            }
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!mouseTracking_) {
                TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd_, 0 };
                TrackMouseEvent(&tme);
                mouseTracking_ = true;
            }
            POINT pt{ static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)) };
            if (draggingIndex_ >= 0 && draggingIndex_ < static_cast<int>(items_.size())) {
                const auto& it = items_[draggingIndex_];
                const int maxVal = (it.kind == ControlKind::MonitorDimSlider)
                    ? kMaxSoftwareDimPercent
                    : ((it.kind == ControlKind::FluxSlider) ? 46 : 100);
                ApplySliderValue(it, SliderValueFromX(it, pt.x, maxVal));
                return 0;
            }
            const int hit = HitTest(pt);
            if (hit != hoveredIndex_) {
                hoveredIndex_ = hit;
                Repaint();
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            mouseTracking_ = false;
            if (hoveredIndex_ != -1) {
                hoveredIndex_ = -1;
                Repaint();
            }
            return 0;

        case WM_LBUTTONDOWN: {
            SetFocus(hwnd_);
            POINT pt{ static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)) };
            const int hit = HitTest(pt);
            if (hit >= 0) {
                focusedIndex_ = hit;
                const auto& it = items_[hit];
                if (it.kind == ControlKind::MasterSlider ||
                    it.kind == ControlKind::MonitorSlider ||
                    it.kind == ControlKind::MonitorDimSlider ||
                    it.kind == ControlKind::FluxSlider) {
                    draggingIndex_ = hit;
                    SetCapture(hwnd_);
                    const int maxVal = (it.kind == ControlKind::MonitorDimSlider)
                        ? kMaxSoftwareDimPercent
                        : ((it.kind == ControlKind::FluxSlider) ? 46 : 100);
                    ApplySliderValue(it, SliderValueFromX(it, pt.x, maxVal));
                } else {
                    ActivateControl(hit);
                }
                Repaint();
            }
            return 0;
        }

        case WM_LBUTTONUP:
            if (draggingIndex_ >= 0) {
                ReleaseCapture();
                draggingIndex_ = -1;
                Repaint();
            }
            return 0;

        case WM_MOUSEWHEEL: {
            POINT pt{ static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)) };
            ScreenToClient(hwnd_, &pt);
            int targetIdx = HitTest(pt);
            if (targetIdx < 0 ||
                (items_[targetIdx].kind != ControlKind::MasterSlider &&
                 items_[targetIdx].kind != ControlKind::MonitorSlider &&
                 items_[targetIdx].kind != ControlKind::MonitorDimSlider &&
                 items_[targetIdx].kind != ControlKind::FluxSlider)) {
                targetIdx = focusedIndex_;
            }
            if (targetIdx >= 0 && targetIdx < static_cast<int>(items_.size())) {
                focusedIndex_ = targetIdx;
                const short delta = GET_WHEEL_DELTA_WPARAM(wp);
                const int step = (delta > 0) ? cfg_.wheelStep : -cfg_.wheelStep;
                AdjustFocusedSlider(step);
            }
            return 0;
        }

        case WM_KEYDOWN: {
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            const int step = shift ? 1 : cfg_.stepSize;
            switch (wp) {
                case VK_ESCAPE:
                    Hide();
                    return 0;
                case VK_TAB:
                    if (!items_.empty()) {
                        const int n = static_cast<int>(items_.size());
                        if (focusedIndex_ < 0) {
                            focusedIndex_ = shift ? (n - 1) : 0;
                        } else {
                            focusedIndex_ = (focusedIndex_ + (shift ? (n - 1) : 1)) % n;
                        }
                        Repaint();
                    }
                    return 0;
                case VK_LEFT:
                case VK_DOWN:
                    AdjustFocusedSlider(-step);
                    return 0;
                case VK_RIGHT:
                case VK_UP:
                    AdjustFocusedSlider(step);
                    return 0;
                case VK_PRIOR:
                    AdjustFocusedSlider(10);
                    return 0;
                case VK_NEXT:
                    AdjustFocusedSlider(-10);
                    return 0;
                case VK_HOME:
                    AdjustFocusedSlider(0, true, 0);
                    return 0;
                case VK_END:
                    AdjustFocusedSlider(0, true, 100);
                    return 0;
                case VK_RETURN:
                case VK_SPACE:
                    ActivateControl(focusedIndex_);
                    return 0;
                default:
                    break;
            }
            return 0;
        }

        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && !suppressHideOnDeactivate_) {
                Hide();
            }
            return 0;

        case WM_DPICHANGED: {
            dpi_ = HIWORD(wp);
            ReleaseFonts();
            EnsureFonts();
            int w = 0, h = 0;
            RecalculateLayout(w, h);
            const auto* suggested = reinterpret_cast<const RECT*>(lp);
            if (suggested) {
                SetWindowPos(hwnd_, HWND_TOPMOST, suggested->left, suggested->top, w, h, SWP_NOACTIVATE);
            }
            Repaint();
            return 0;
        }

        default:
            return DefWindowProcW(hwnd_, msg, wp, lp);
    }
}

} // namespace bm
