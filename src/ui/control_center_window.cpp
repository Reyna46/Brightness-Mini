#include "ui/control_center_window.h"
#include "core/brightness_math.h"
#include "core/config.h"
#include "monitor/mccs_capabilities.h"
#include "monitor/monitor_db.h"
#include "ui/hotkeys.h"
#include "resource.h"

#include <commctrl.h>
#include <commdlg.h>
#include <uxtheme.h>
#include <algorithm>
#include <cstdlib>

namespace bm {

namespace {
constexpr wchar_t kCenterClassName[] = L"BrightnessMini_ControlCenterWnd";
constexpr wchar_t kRollbackClassName[] = L"BrightnessMini_ModeConfirmWnd";
constexpr UINT_PTR kPowerUiTimerId = 61;

// Static control IDs
constexpr int IDC_TAB_MAIN           = 4001;
constexpr int IDC_CB_MONITOR_SEL     = 4002;

// Tab 0 (Virtual Remote)
constexpr int IDC_BTN_REFRESH_CAPS   = 4101;
constexpr int IDC_BTN_BACKUP_SNAP    = 4102;
constexpr int IDC_BTN_RESTORE_SNAP   = 4103;
constexpr int IDC_BTN_FACTORY_RESET  = 4104;
constexpr int IDC_BTN_EXPORT_REPORT  = 4105;
constexpr int IDC_VCP_WIDGET_BASE    = 4200; // 4200..4260 dynamic VCP widgets

// Tab 1 (Display & Windows)
constexpr int IDC_CB_RESOLUTION      = 4301;
constexpr int IDC_CB_REFRESH         = 4302;
constexpr int IDC_CB_ORIENTATION     = 4303;
constexpr int IDC_BTN_APPLY_MODE     = 4304;
constexpr int IDC_CHK_HDR            = 4305;
constexpr int IDC_BTN_SET_PRIMARY    = 4306;
constexpr int IDC_BTN_OPEN_SCALING   = 4307;

// Tab 2 (Profiles & Limits)
constexpr int IDC_BTN_SAVE_MON_PREFS = 4401;
constexpr int IDC_BTN_SAVE_PRESETS   = 4402;
constexpr int IDC_BTN_PRESET_BASE    = 4410; // 4410..4414
constexpr int IDC_BTN_PROF_SAVE      = 4420;
constexpr int IDC_BTN_PROF_APPLY     = 4421;
constexpr int IDC_BTN_PROF_DELETE    = 4422;
constexpr int IDC_BTN_PROF_IMPORT    = 4423;
constexpr int IDC_BTN_PROF_EXPORT    = 4424;

// Tab 3 (Power Manager)
constexpr int IDC_BTN_MON_OFF_ALL    = 4501;
constexpr int IDC_BTN_MON_OFF_ONE    = 4502;
constexpr int IDC_BTN_MON_START_DUR  = 4503;
constexpr int IDC_BTN_MON_START_CLK  = 4504;
constexpr int IDC_BTN_MON_CANCEL     = 4505;
constexpr int IDC_BTN_INACTIVITY_SET = 4506;
constexpr int IDC_BTN_PC_RUN_NOW     = 4507;
constexpr int IDC_BTN_PC_START_DUR   = 4508;
constexpr int IDC_BTN_PC_START_CLK   = 4509;
constexpr int IDC_BTN_PC_CANCEL      = 4510;
constexpr int IDC_BTN_PWR_SAVE_PREFS = 4511;
constexpr int IDC_BTN_MON_QUICK_BASE = 4520; // 8 quick presets
constexpr int IDC_BTN_PC_QUICK_BASE  = 4530; // 8 quick presets

// Tab 4 (App, Eco Mode & Hotkeys)
constexpr int IDC_BTN_APP_DEFAULTS   = 4601;
constexpr int IDC_BTN_APP_SAVE       = 4602;
constexpr int IDC_BTN_APP_CLOSE      = 4603;

constexpr uint32_t kQuickPresetMins[8] = { 5, 10, 15, 30, 60, 120, 180, 240 };

int ReadEditInt(HWND ed, int fallback) {
    if (!ed) return fallback;
    wchar_t buf[32]{};
    GetWindowTextW(ed, buf, ARRAYSIZE(buf));
    if (buf[0] == L'\0') return fallback;
    wchar_t* end = nullptr;
    long v = wcstol(buf, &end, 10);
    return (end == buf) ? fallback : static_cast<int>(v);
}

void SetEditInt(HWND ed, int val) {
    if (!ed) return;
    wchar_t buf[16]{};
    wsprintfW(buf, L"%d", val);
    SetWindowTextW(ed, buf);
}

std::wstring TrimW(const std::wstring& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == L' ' || s[a] == L'\t')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t')) --b;
    return s.substr(a, b - a);
}

// 15-second modal confirmation countdown dialog for Resolution / Refresh / Orientation changes
struct ModeConfirmState {
    bool   confirmed = false;
    bool   done = false;
    int    secondsLeft = 15;
    HWND   lbl = nullptr;
    HFONT  font = nullptr;
    HBRUSH bg = nullptr;
    ThemePalette theme{};
};

LRESULT CALLBACK ModeConfirmWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<ModeConfirmState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        st = static_cast<ModeConfirmState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
    }
    if (!st) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, st->theme.textPrimary);
            SetBkColor(hdc, st->theme.bg);
            return reinterpret_cast<LRESULT>(st->bg);
        }
        case WM_ERASEBKGND: {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(reinterpret_cast<HDC>(wp), &rc, st->bg);
            return 1;
        }
        case WM_TIMER:
            if (wp == 1) {
                --st->secondsLeft;
                if (st->secondsLeft <= 0) {
                    st->confirmed = false;
                    st->done = true;
                    DestroyWindow(hwnd);
                    return 0;
                }
                wchar_t msgBuf[160]{};
                wsprintfW(msgBuf, L"Keep these display settings?\nAutomatically reverting in %d seconds...", st->secondsLeft);
                SetWindowTextW(st->lbl, msgBuf);
                return 0;
            }
            break;
        case WM_COMMAND:
            if (LOWORD(wp) == IDYES) {
                st->confirmed = true;
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            if (LOWORD(wp) == IDNO) {
                st->confirmed = false;
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_CLOSE:
            st->confirmed = false;
            st->done = true;
            DestroyWindow(hwnd);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

bool ShowDisplayModeConfirmDialog(HINSTANCE hInst, HWND parent, UINT dpi) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = ModeConfirmWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kRollbackClassName;
    RegisterClassExW(&wc);

    ModeConfirmState st{};
    st.theme = BuildThemePalette(IsAppsDarkMode());
    st.font = CreateUiFont(dpi, 9, FW_NORMAL);
    st.bg = CreateSolidBrush(st.theme.bg);

    const int w = ScaleDpi(360, dpi);
    const int h = ScaleDpi(148, dpi);
    const int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    HWND dlg = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_DLGMODALFRAME,
        kRollbackClassName,
        L"Confirm Display Settings",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        x, y, w, h,
        parent, nullptr, hInst, &st);
    if (!dlg) {
        DeleteObject(st.font);
        DeleteObject(st.bg);
        return false;
    }
    ApplyModernWindowChrome(dlg, st.theme.dark, true);

    const int pad = ScaleDpi(16, dpi);
    st.lbl = CreateWindowExW(0, L"STATIC",
                             L"Keep these display settings?\nAutomatically reverting in 15 seconds...",
                             WS_CHILD | WS_VISIBLE | SS_LEFT,
                             pad, pad, w - pad * 2 - ScaleDpi(16, dpi), ScaleDpi(42, dpi),
                             dlg, nullptr, hInst, nullptr);
    SendMessageW(st.lbl, WM_SETFONT, reinterpret_cast<WPARAM>(st.font), TRUE);

    HWND bKeep = CreateWindowExW(0, L"BUTTON", L"Keep Changes",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                 pad, ScaleDpi(68, dpi), ScaleDpi(120, dpi), ScaleDpi(28, dpi),
                                 dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDYES)), hInst, nullptr);
    HWND bRev = CreateWindowExW(0, L"BUTTON", L"Revert Now",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                pad + ScaleDpi(132, dpi), ScaleDpi(68, dpi), ScaleDpi(120, dpi), ScaleDpi(28, dpi),
                                dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDNO)), hInst, nullptr);
    SendMessageW(bKeep, WM_SETFONT, reinterpret_cast<WPARAM>(st.font), TRUE);
    SendMessageW(bRev,  WM_SETFONT, reinterpret_cast<WPARAM>(st.font), TRUE);
    ApplyControlDarkTheme(bKeep, st.theme.dark);
    ApplyControlDarkTheme(bRev,  st.theme.dark);

    if (parent) EnableWindow(parent, FALSE);
    SetTimer(dlg, 1, 1000, nullptr);
    SetForegroundWindow(dlg);

    MSG m{};
    while (!st.done && GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }

    if (parent) {
        EnableWindow(parent, TRUE);
        SetForegroundWindow(parent);
    }
    DeleteObject(st.font);
    DeleteObject(st.bg);
    return st.confirmed;
}

} // namespace

ControlCenterWindow::~ControlCenterWindow() {
    Close();
}

void ControlCenterWindow::Open(HINSTANCE hInst, HWND ownerHost,
                               const AppConfig& cfg,
                               const std::vector<MonitorInfo>& monitors,
                               MonitorWorker* worker,
                               PowerManager* powerMgr,
                               int initialTab,
                               ControlCenterCallbacks callbacks) {
    if (hwnd_) {
        ShowWindow(hwnd_, SW_RESTORE);
        SetForegroundWindow(hwnd_);
        if (initialTab >= 0 && initialTab <= 4 && initialTab != activeTab_) {
            TabCtrl_SetCurSel(tabCtrl_, initialTab);
            SwitchTab(initialTab);
        }
        return;
    }

    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_TAB_CLASSES | ICC_BAR_CLASSES | ICC_HOTKEY_CLASS | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    hInst_ = hInst;
    ownerHost_ = ownerHost;
    cfg_ = cfg;
    monitors_ = monitors;
    worker_ = worker;
    powerMgr_ = powerMgr;
    callbacks_ = std::move(callbacks);
    activeTab_ = std::clamp(initialTab, 0, 4);
    selectedMonitorIdx_ = monitors_.empty() ? -1 : 0;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst_;
    wc.hIcon = LoadIconW(hInst_, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kCenterClassName;
    RegisterClassExW(&wc);

    theme_ = BuildThemePalette(IsAppsDarkMode());
    dpi_ = GetEffectiveDpi(ownerHost_);

    const int w = ScaleDpi(680, dpi_);
    const int h = ScaleDpi(610, dpi_);
    const int sx = GetSystemMetrics(SM_CXSCREEN);
    const int sy = GetSystemMetrics(SM_CYSCREEN);
    const int x = std::max(16, (sx - w) / 2);
    const int y = std::max(16, (sy - h) / 2);

    hwnd_ = CreateWindowExW(
        0,
        kCenterClassName,
        L"Brightness Mini — Monitor Control Center",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE,
        x, y, w, h,
        nullptr, nullptr, hInst_, this);

    if (hwnd_) {
        ApplyModernWindowChrome(hwnd_, theme_.dark, true);
        SetForegroundWindow(hwnd_);
    }
}

void ControlCenterWindow::Close() noexcept {
    if (hwnd_) {
        KillTimer(hwnd_, kPowerUiTimerId);
        HWND h = hwnd_;
        hwnd_ = nullptr;
        DestroyWindow(h);
    }
    tabCtrls_.clear();
    vcpWidgets_.clear();
    if (font_)      { DeleteObject(font_);      font_ = nullptr; }
    if (fontBold_)  { DeleteObject(fontBold_);  fontBold_ = nullptr; }
    if (fontSmall_) { DeleteObject(fontSmall_); fontSmall_ = nullptr; }
    if (bgBrush_)   { DeleteObject(bgBrush_);   bgBrush_ = nullptr; }
    if (editBrush_) { DeleteObject(editBrush_); editBrush_ = nullptr; }
}

const MonitorInfo* ControlCenterWindow::SelectedMonitor() const noexcept {
    if (selectedMonitorIdx_ >= 0 && selectedMonitorIdx_ < static_cast<int>(monitors_.size())) {
        return &monitors_[selectedMonitorIdx_];
    }
    return nullptr;
}

HWND ControlCenterWindow::AddCtrl(DWORD exStyle, const wchar_t* cls, const wchar_t* text, DWORD style,
                                  int x, int y, int w, int h, int id, bool bold, bool isCheck, bool isCombo) {
    HWND c = CreateWindowExW(exStyle, cls, text, style, x, y, w, h, hwnd_,
                             id ? reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)) : nullptr,
                             hInst_, nullptr);
    if (!c) return nullptr;
    SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(bold ? fontBold_ : font_), TRUE);
    if (isCheck) {
        if (theme_.dark) SetWindowTheme(c, L"", L"");
    } else if (isCombo) {
        if (theme_.dark) SetWindowTheme(c, L"DarkMode_CFD", nullptr);
    } else {
        ApplyControlDarkTheme(c, theme_.dark);
    }
    tabCtrls_.push_back(c);
    return c;
}

void ControlCenterWindow::CreateBaseLayout() {
    auto S = [&](int px) { return ScaleDpi(px, dpi_); };
    font_      = CreateUiFont(dpi_, 9, FW_NORMAL);
    fontBold_  = CreateUiFont(dpi_, 9, FW_SEMIBOLD);
    fontSmall_ = CreateUiFont(dpi_, 8, FW_NORMAL);
    bgBrush_   = CreateSolidBrush(theme_.bg);
    editBrush_ = CreateSolidBrush(theme_.cardBg);

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int cw = rc.right - rc.left;
    const int ch = rc.bottom - rc.top;
    const int pad = S(12);

    // Top Monitor Selector bar
    lblMonSel_ = CreateWindowExW(0, L"STATIC", L"Target Monitor:", WS_CHILD | WS_VISIBLE | SS_LEFT,
                                 pad, pad + S(4), S(104), S(20), hwnd_, nullptr, hInst_, nullptr);
    SendMessageW(lblMonSel_, WM_SETFONT, reinterpret_cast<WPARAM>(fontBold_), TRUE);

    cbMonSel_ = CreateWindowExW(0, L"COMBOBOX", L"",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                pad + S(108), pad, cw - pad * 2 - S(108), S(200), hwnd_,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CB_MONITOR_SEL)),
                                hInst_, nullptr);
    SendMessageW(cbMonSel_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    if (theme_.dark) SetWindowTheme(cbMonSel_, L"DarkMode_CFD", nullptr);

    // Main Tab Control
    tabCtrl_ = CreateWindowExW(0, WC_TABCONTROLW, L"",
                               WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | TCS_TABS,
                               pad, pad + S(32), cw - pad * 2, ch - pad * 2 - S(32),
                               hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TAB_MAIN)),
                               hInst_, nullptr);
    SendMessageW(tabCtrl_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);

    const wchar_t* tabs[5] = {
        L"Virtual Remote",
        L"Display & Windows",
        L"Profiles & Limits",
        L"Power Manager",
        L"App, Eco & Hotkeys"
    };
    for (int i = 0; i < 5; ++i) {
        TCITEMW tie{};
        tie.mask = TCIF_TEXT;
        tie.pszText = const_cast<LPWSTR>(tabs[i]);
        TabCtrl_InsertItem(tabCtrl_, i, &tie);
    }
    TabCtrl_SetCurSel(tabCtrl_, activeTab_);

    RefreshMonitorSelector();
    SwitchTab(activeTab_);
}

void ControlCenterWindow::RefreshMonitorSelector() {
    if (!cbMonSel_) return;
    SendMessageW(cbMonSel_, CB_RESETCONTENT, 0, 0);
    if (monitors_.empty()) {
        SendMessageW(cbMonSel_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"(No displays detected)"));
        SendMessageW(cbMonSel_, CB_SETCURSEL, 0, 0);
        selectedMonitorIdx_ = -1;
        return;
    }
    for (size_t i = 0; i < monitors_.size(); ++i) {
        const auto& m = monitors_[i];
        wchar_t label[200]{};
        wsprintfW(label, L"%u: %s  [%s | %s%s]",
                  static_cast<unsigned>(i + 1),
                  m.DisplayTitle().c_str(),
                  ControlMethodLabel(m.method),
                  m.connectionType.empty() ? L"Display" : m.connectionType.c_str(),
                  m.isPrimary ? L" • Primary" : L"");
        SendMessageW(cbMonSel_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    }
    selectedMonitorIdx_ = std::clamp(selectedMonitorIdx_, 0, static_cast<int>(monitors_.size()) - 1);
    SendMessageW(cbMonSel_, CB_SETCURSEL, static_cast<WPARAM>(selectedMonitorIdx_), 0);
}

void ControlCenterWindow::DestroyActiveTabControls() noexcept {
    KillTimer(hwnd_, kPowerUiTimerId);
    for (HWND c : tabCtrls_) {
        if (c && IsWindow(c)) DestroyWindow(c);
    }
    tabCtrls_.clear();
    vcpWidgets_.clear();
    edHwSummary_ = lblRemoteStatus_ = btnFactoryReset_ = btnRestoreSnap_ = nullptr;
    cbResolution_ = cbRefresh_ = cbOrientation_ = chkHdr_ = btnSetPrimary_ = lblDpiScale_ = nullptr;
    edCustomName_ = edMinBr_ = edMaxBr_ = chkCtrlEnabled_ = chkSyncMaster_ = chkHideMon_ = nullptr;
    edPresetNight_ = edPresetRead_ = edPresetWork_ = edPresetGame_ = edPresetDay_ = lbProfiles_ = edProfileName_ = nullptr;
    btnMonOffSingle_ = edMonHours_ = edMonMins_ = edMonClkH_ = edMonClkM_ = chkMonDaily_ = nullptr;
    edInactivityMins_ = lblMonTimerStatus_ = cbPcAction_ = edPcHours_ = edPcMins_ = edPcClkH_ = edPcClkM_ = nullptr;
    chkPcDaily_ = edWarnSecs_ = chkWarnBefore_ = lblPcTimerStatus_ = nullptr;
    chkEcoMode_ = chkFluxAuto_ = edFluxSetH_ = edFluxSetM_ = edFluxRiseH_ = edFluxRiseM_ = edFluxNightK_ = nullptr;
    chkStartup_ = chkRestoreStartup_ = chkRestoreResume_ = chkSmoothFade_ = nullptr;
    chkSyncOpen_ = chkAcrylic_ = chkSoftDim_ = chkHotkeysEn_ = edStep_ = edWheel_ = nullptr;
    hkUp_ = hkDown_ = hkNight_ = hkWork_ = hkDay_ = hkRecover_ = nullptr;
}

void ControlCenterWindow::SwitchTab(int tabIdx) {
    activeTab_ = std::clamp(tabIdx, 0, 4);
    DestroyActiveTabControls();

    switch (activeTab_) {
        case 0: BuildTabRemote(); break;
        case 1: BuildTabDisplay(); break;
        case 2: BuildTabProfiles(); break;
        case 3: BuildTabPower(); break;
        case 4: BuildTabAppSettings(); break;
        default: break;
    }

    InvalidateRect(hwnd_, nullptr, TRUE);
}

void ControlCenterWindow::BuildTabRemote() {
    auto S = [&](int px) { return ScaleDpi(px, dpi_); };
    const int x0 = S(26);
    const int y0 = S(78);
    const int wFull = S(612);

    // Hardware Identification Summary Box (read-only multiline edit)
    edHwSummary_ = AddCtrl(0, L"EDIT", L"",
                           WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                           x0, y0, wFull, S(76), 0, false);
    SendMessageW(edHwSummary_, WM_SETFONT, reinterpret_cast<WPARAM>(fontSmall_), TRUE);

    // Action Buttons Row
    const int btnY = y0 + S(84);
    const int btnH = S(26);
    AddCtrl(0, L"BUTTON", L"Refresh Caps",   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x0,            btnY, S(104), btnH, IDC_BTN_REFRESH_CAPS);
    AddCtrl(0, L"BUTTON", L"Backup VCP",     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x0 + S(110),   btnY, S(92),  btnH, IDC_BTN_BACKUP_SNAP);
    btnRestoreSnap_ = AddCtrl(0, L"BUTTON", L"Restore Backup", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x0 + S(208), btnY, S(108), btnH, IDC_BTN_RESTORE_SNAP);
    btnFactoryReset_ = AddCtrl(0, L"BUTTON", L"Factory Reset", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x0 + S(322), btnY, S(104), btnH, IDC_BTN_FACTORY_RESET);
    AddCtrl(0, L"BUTTON", L"Export Report...", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x0 + S(432), btnY, S(116), btnH, IDC_BTN_EXPORT_REPORT);

    lblRemoteStatus_ = AddCtrl(0, L"STATIC", L"Discovering monitor MCCS/VCP capabilities...",
                               WS_CHILD | WS_VISIBLE | SS_LEFT,
                               x0, btnY + S(32), wFull, S(20), 0, true);

    RefreshRemoteHardwareSummary();

    if (const auto* mon = SelectedMonitor()) {
        if (worker_ && worker_->GetCapabilitiesSnapshot(mon->id, currentCaps_) && currentCaps_.probed) {
            PopulateDynamicVcpControls();
        } else if (callbacks_.onRequestCaps) {
            callbacks_.onRequestCaps(mon->id, false);
        }
    }
}

void ControlCenterWindow::RefreshRemoteHardwareSummary() {
    if (!edHwSummary_) return;
    const auto* mon = SelectedMonitor();
    if (!mon) {
        SetWindowTextW(edHwSummary_, L"No monitor selected.");
        return;
    }

    MonitorDbEntry db{};
    const bool hasDb = LookupMonitorDbQuirks(mon->edid.manufacturerCode, mon->edid.modelName, db);

    wchar_t buf[1024]{};
    wchar_t mfgDate[48] = L"N/A";
    if (mon->edid.valid && mon->edid.mfgYear >= 1990) {
        wsprintfW(mfgDate, L"Week %u / %u", mon->edid.mfgWeek, mon->edid.mfgYear);
    }
    wchar_t nativeRes[32] = L"N/A";
    if (mon->edid.nativeWidth > 0) {
        wsprintfW(nativeRes, L"%ux%u", mon->edid.nativeWidth, mon->edid.nativeHeight);
    }

    wsprintfW(buf,
              L"Manufacturer: %s (%s)   |   Model: %s   |   Serial: %s\r\n"
              L"Hardware ID: %s   |   Mfg Date: %s   |   Connection: %s   |   Native: %s\r\n"
              L"Backend: %s   |   MCCS: %s   |   Firmware: %s%s%s",
              mon->edid.manufacturerName.empty() ? L"Unknown" : mon->edid.manufacturerName.c_str(),
              mon->edid.manufacturerCode.empty() ? L"---" : mon->edid.manufacturerCode.c_str(),
              mon->edid.modelName.empty() ? mon->friendlyName.c_str() : mon->edid.modelName.c_str(),
              mon->edid.serialNumber.empty() ? L"N/A" : mon->edid.serialNumber.c_str(),
              mon->edid.hardwareId.empty() ? mon->deviceName.c_str() : mon->edid.hardwareId.c_str(),
              mfgDate,
              mon->connectionType.empty() ? L"Unknown" : mon->connectionType.c_str(),
              nativeRes,
              ControlMethodLabel(mon->method),
              currentCaps_.mccsVersion.empty() ? L"Detecting..." : currentCaps_.mccsVersion.c_str(),
              currentCaps_.firmwareVersion.empty() ? L"N/A" : currentCaps_.firmwareVersion.c_str(),
              hasDb ? L"\r\nNote: " : L"",
              hasDb ? db.notes.c_str() : L"");
    SetWindowTextW(edHwSummary_, buf);
}

void ControlCenterWindow::PopulateDynamicVcpControls() {
    if (activeTab_ != 0) return;

    // Remove previously generated dynamic VCP widgets only (keep summary box + action buttons)
    for (auto& w : vcpWidgets_) {
        if (w.label)      DestroyWindow(w.label);
        if (w.control)    DestroyWindow(w.control);
        if (w.valueLabel) DestroyWindow(w.valueLabel);
    }
    vcpWidgets_.clear();

    const auto* mon = SelectedMonitor();
    if (!mon) return;

    RefreshRemoteHardwareSummary();

    const bool hasFactoryReset = currentCaps_.IsWritableOrSupported(vcp::kFactoryReset);
    if (btnFactoryReset_) EnableWindow(btnFactoryReset_, hasFactoryReset ? TRUE : FALSE);
    if (btnRestoreSnap_)  EnableWindow(btnRestoreSnap_, (worker_ && worker_->HasSnapshot(mon->id)) ? TRUE : FALSE);

    auto S = [&](int px) { return ScaleDpi(px, dpi_); };
    const int xLeft = S(26);
    const int colW = S(298);
    const int colGap = S(16);
    const int yStart = S(222);
    const int rowStep = S(30);
    const int maxRowsPerCol = 10; // Up to 20 dynamic controls across 2 crisp columns

    int placed = 0;
    int unsupportedCount = 0;
    std::wstring unsupportedSample;

    for (const auto& f : currentCaps_.features) {
        if (f.isWriteOnly || f.status == VcpCapabilityStatus::ReadOnly) continue;
        if (f.status != VcpCapabilityStatus::Writable && f.status != VcpCapabilityStatus::Supported) {
            ++unsupportedCount;
            if (unsupportedSample.size() < 90) {
                if (!unsupportedSample.empty()) unsupportedSample += L", ";
                unsupportedSample += f.name;
            }
            continue;
        }
        if (placed >= maxRowsPerCol * 2) break;

        const int col = placed / maxRowsPerCol;
        const int row = placed % maxRowsPerCol;
        const int rx = xLeft + col * (colW + colGap);
        const int ry = yStart + row * rowStep;

        DynamicVcpWidget w{};
        w.code = f.code;
        w.maxVal = std::max<uint32_t>(1, f.maxValue);
        w.controlId = IDC_VCP_WIDGET_BASE + placed;

        w.label = AddCtrl(0, L"STATIC", f.name.c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT | SS_ENDELLIPSIS,
                          rx, ry + S(4), S(124), S(18));

        if (f.isContinuous && f.allowedValues.empty()) {
            w.isSlider = true;
            w.control = AddCtrl(0, TRACKBAR_CLASSW, L"",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS,
                                rx + S(126), ry, S(130), S(24), w.controlId);
            const uint32_t mx = (f.code == vcp::kBrightness) ? 100U : w.maxVal;
            const uint32_t cur = (f.code == vcp::kBrightness)
                ? static_cast<uint32_t>(mon->brightness)
                : std::min(f.currentValue, mx);
            w.maxVal = mx;
            SendMessageW(w.control, TBM_SETRANGE, TRUE, MAKELPARAM(0, static_cast<WORD>(std::min<uint32_t>(mx, 1000))));
            SendMessageW(w.control, TBM_SETPOS, TRUE, static_cast<LPARAM>(cur));

            wchar_t vb[16]{};
            wsprintfW(vb, f.code == vcp::kBrightness ? L"%u%%" : L"%u", cur);
            w.valueLabel = AddCtrl(0, L"STATIC", vb, WS_CHILD | WS_VISIBLE | SS_RIGHT,
                                   rx + S(258), ry + S(4), S(38), S(18), 0, true);
        } else {
            w.isSlider = false;
            w.control = AddCtrl(0, L"COMBOBOX", L"",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                rx + S(126), ry, S(170), S(180), w.controlId, false, false, true);

            w.comboValues = f.allowedValues;
            // Ensure current hardware value is present in discrete list
            if (std::find(w.comboValues.begin(), w.comboValues.end(), f.currentValue) == w.comboValues.end()) {
                w.comboValues.push_back(f.currentValue);
            }
            int curSel = 0;
            for (size_t i = 0; i < w.comboValues.size(); ++i) {
                const uint32_t val = w.comboValues[i];
                const std::wstring lbl = FormatVcpDiscreteValue(f.code, val, mon->edid.manufacturerCode);
                SendMessageW(w.control, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lbl.c_str()));
                if (val == f.currentValue) curSel = static_cast<int>(i);
            }
            SendMessageW(w.control, CB_SETCURSEL, static_cast<WPARAM>(curSel), 0);
        }

        vcpWidgets_.push_back(std::move(w));
        ++placed;
    }

    if (lblRemoteStatus_) {
        wchar_t statusBuf[256]{};
        if (placed == 0) {
            wsprintfW(statusBuf, L"No writable DDC/CI VCP controls exposed by this display (%s).",
                      ControlMethodLabel(mon->method));
        } else {
            wsprintfW(statusBuf, L"Verified writable controls: %d (%s) — %d unverified/unsupported hidden.",
                      placed,
                      currentCaps_.fromCache ? L"Cached + Live Values" : L"Live MCCS Probe",
                      unsupportedCount);
        }
        SetWindowTextW(lblRemoteStatus_, statusBuf);
    }
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void ControlCenterWindow::BuildTabDisplay() {
    auto S = [&](int px) { return ScaleDpi(px, dpi_); };
    const int x0 = S(26);
    int y = S(84);

    AddCtrl(0, L"STATIC", L"Windows Display Mode & Output Configuration", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y, S(560), S(20), 0, true);
    y += S(28);

    AddCtrl(0, L"STATIC", L"Resolution:",   WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y + S(4), S(120), S(18));
    cbResolution_ = AddCtrl(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                            x0 + S(126), y, S(210), S(200), IDC_CB_RESOLUTION, false, false, true);
    y += S(32);

    AddCtrl(0, L"STATIC", L"Refresh Rate:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y + S(4), S(120), S(18));
    cbRefresh_ = AddCtrl(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                         x0 + S(126), y, S(210), S(180), IDC_CB_REFRESH, false, false, true);
    y += S(32);

    AddCtrl(0, L"STATIC", L"Orientation:",  WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y + S(4), S(120), S(18));
    cbOrientation_ = AddCtrl(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                             x0 + S(126), y, S(210), S(140), IDC_CB_ORIENTATION, false, false, true);
    SendMessageW(cbOrientation_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(OrientationLabel(DMDO_DEFAULT)));
    SendMessageW(cbOrientation_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(OrientationLabel(DMDO_90)));
    SendMessageW(cbOrientation_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(OrientationLabel(DMDO_180)));
    SendMessageW(cbOrientation_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(OrientationLabel(DMDO_270)));
    y += S(36);

    AddCtrl(0, L"BUTTON", L"Apply Display Mode (with 15s Auto-Rollback)",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
            x0 + S(126), y, S(280), S(28), IDC_BTN_APPLY_MODE);
    y += S(46);

    AddCtrl(0, L"STATIC", L"HDR, Primary Display & Windows Scaling", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y, S(560), S(20), 0, true);
    y += S(26);

    chkHdr_ = AddCtrl(0, L"BUTTON", L"Enable HDR (Windows Advanced Color)",
                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                      x0, y, S(380), S(22), IDC_CHK_HDR, false, true);
    y += S(32);

    btnSetPrimary_ = AddCtrl(0, L"BUTTON", L"Set as Primary Display",
                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                             x0, y, S(200), S(28), IDC_BTN_SET_PRIMARY);
    y += S(40);

    lblDpiScale_ = AddCtrl(0, L"STATIC", L"Windows DPI Scaling: 100%",
                           WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y + S(4), S(240), S(20));
    AddCtrl(0, L"BUTTON", L"Open Windows Scaling Settings...",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            x0 + S(248), y, S(220), S(28), IDC_BTN_OPEN_SCALING);

    PopulateDisplayModeControls();
}

void ControlCenterWindow::PopulateDisplayModeControls() {
    if (activeTab_ != 1) return;
    const auto* mon = SelectedMonitor();
    if (!mon) return;

    currentDisplaySnap_ = QueryWindowsDisplaySettings(
        mon->deviceName, mon->hMonitor, mon->hasDisplayConfigIds, mon->adapterId, mon->targetId);

    uniqueRes_.clear();
    SendMessageW(cbResolution_, CB_RESETCONTENT, 0, 0);
    int curResIdx = 0;
    for (const auto& m : currentDisplaySnap_.supportedModes) {
        bool exists = false;
        for (const auto& r : uniqueRes_) {
            if (r.first == m.width && r.second == m.height) { exists = true; break; }
        }
        if (!exists) {
            if (m.width == currentDisplaySnap_.currentWidth && m.height == currentDisplaySnap_.currentHeight) {
                curResIdx = static_cast<int>(uniqueRes_.size());
            }
            uniqueRes_.emplace_back(m.width, m.height);
            wchar_t buf[32]{};
            wsprintfW(buf, L"%u x %u", m.width, m.height);
            SendMessageW(cbResolution_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(buf));
        }
    }
    if (!uniqueRes_.empty()) {
        SendMessageW(cbResolution_, CB_SETCURSEL, static_cast<WPARAM>(curResIdx), 0);
    }
    PopulateRefreshRatesForSelectedRes();

    SendMessageW(cbOrientation_, CB_SETCURSEL, static_cast<WPARAM>(currentDisplaySnap_.currentOrientation % 4), 0);

    if (chkHdr_) {
        if (currentDisplaySnap_.hdrSupported) {
            SetWindowTextW(chkHdr_, L"Enable HDR (Windows Advanced Color)");
            EnableWindow(chkHdr_, TRUE);
            SendMessageW(chkHdr_, BM_SETCHECK, currentDisplaySnap_.hdrEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
        } else {
            SetWindowTextW(chkHdr_, L"HDR: Not supported by this display / connection");
            SendMessageW(chkHdr_, BM_SETCHECK, BST_UNCHECKED, 0);
            EnableWindow(chkHdr_, FALSE);
        }
    }

    if (btnSetPrimary_) {
        SetWindowTextW(btnSetPrimary_, mon->isPrimary ? L"Already Primary Display" : L"Set as Primary Display");
        EnableWindow(btnSetPrimary_, mon->isPrimary ? FALSE : TRUE);
    }

    if (lblDpiScale_) {
        wchar_t sb[64]{};
        wsprintfW(sb, L"Windows DPI Scaling: %u%% (documented API)", currentDisplaySnap_.dpiScalePercent);
        SetWindowTextW(lblDpiScale_, sb);
    }
}

void ControlCenterWindow::PopulateRefreshRatesForSelectedRes() {
    if (!cbRefresh_ || !cbResolution_) return;
    SendMessageW(cbRefresh_, CB_RESETCONTENT, 0, 0);
    const int sel = static_cast<int>(SendMessageW(cbResolution_, CB_GETCURSEL, 0, 0));
    if (sel < 0 || sel >= static_cast<int>(uniqueRes_.size())) return;

    const auto [w, h] = uniqueRes_[sel];
    int curHzIdx = 0;
    int idx = 0;
    for (const auto& m : currentDisplaySnap_.supportedModes) {
        if (m.width == w && m.height == h) {
            wchar_t buf[24]{};
            wsprintfW(buf, L"%u Hz", m.refreshHz);
            SendMessageW(cbRefresh_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(buf));
            if (m.refreshHz == currentDisplaySnap_.currentRefreshHz) curHzIdx = idx;
            ++idx;
        }
    }
    if (idx > 0) SendMessageW(cbRefresh_, CB_SETCURSEL, static_cast<WPARAM>(curHzIdx), 0);
}

void ControlCenterWindow::HandleApplyDisplayModeWithRollback() {
    const auto* mon = SelectedMonitor();
    if (!mon || !cbResolution_ || !cbRefresh_ || !cbOrientation_) return;

    const int resSel = static_cast<int>(SendMessageW(cbResolution_, CB_GETCURSEL, 0, 0));
    if (resSel < 0 || resSel >= static_cast<int>(uniqueRes_.size())) return;
    const auto [w, h] = uniqueRes_[resSel];

    wchar_t hzBuf[32]{};
    GetWindowTextW(cbRefresh_, hzBuf, ARRAYSIZE(hzBuf));
    const uint32_t hz = static_cast<uint32_t>(std::max<long>(24, wcstol(hzBuf, nullptr, 10)));
    const DWORD orient = static_cast<DWORD>(std::clamp<int>(static_cast<int>(SendMessageW(cbOrientation_, CB_GETCURSEL, 0, 0)), 0, 3));

    DisplayModeBackup backup{};
    if (!ApplyDisplayModeTemporary(mon->deviceName, w, h, hz, orient, backup)) {
        MessageBoxW(hwnd_, L"The selected resolution, refresh rate, or orientation was rejected by the display driver (CDS_TEST failed).",
                    L"Display Mode Unsupported", MB_OK | MB_ICONWARNING);
        return;
    }

    if (ShowDisplayModeConfirmDialog(hInst_, hwnd_, dpi_)) {
        CommitDisplayMode(mon->deviceName, w, h, hz, orient);
        if (callbacks_.onDisplayTopologyChanged) callbacks_.onDisplayTopologyChanged();
    } else {
        RollbackDisplayMode(backup);
    }
    PopulateDisplayModeControls();
}

void ControlCenterWindow::BuildTabProfiles() {
    auto S = [&](int px) { return ScaleDpi(px, dpi_); };
    const int x0 = S(26);
    int y = S(80);

    // Per-monitor identity, limits, sync & enable/disable
    AddCtrl(0, L"STATIC", L"Selected Monitor Settings, Limits & Sync", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y, S(600), S(18), 0, true);
    y += S(22);

    AddCtrl(0, L"STATIC", L"Custom Name:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y + S(3), S(94), S(18));
    edCustomName_ = AddCtrl(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, x0 + S(98), y, S(210), S(23));

    AddCtrl(0, L"STATIC", L"Min %:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0 + S(320), y + S(3), S(44), S(18));
    edMinBr_ = AddCtrl(0, L"EDIT", L"0", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(366), y, S(44), S(23));

    AddCtrl(0, L"STATIC", L"Max %:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0 + S(422), y + S(3), S(46), S(18));
    edMaxBr_ = AddCtrl(0, L"EDIT", L"100", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(470), y, S(44), S(23));

    AddCtrl(0, L"BUTTON", L"Save", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x0 + S(524), y, S(86), S(24), IDC_BTN_SAVE_MON_PREFS);
    y += S(28);

    chkCtrlEnabled_ = AddCtrl(0, L"BUTTON", L"Enable control",       WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0, y, S(130), S(20), 0, false, true);
    chkSyncMaster_  = AddCtrl(0, L"BUTTON", L"Sync with Master",     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0 + S(142), y, S(150), S(20), 0, false, true);
    chkHideMon_     = AddCtrl(0, L"BUTTON", L"Hide from tray popup", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0 + S(304), y, S(180), S(20), 0, false, true);
    y += S(30);

    // Built-in Presets (Night, Reading, Work, Gaming, Day)
    AddCtrl(0, L"STATIC", L"Built-in Presets (0–100%)", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y, S(600), S(18), 0, true);
    y += S(22);

    const wchar_t* pLbls[5] = { L"Night:", L"Read:", L"Work:", L"Game:", L"Day:" };
    HWND* pEdits[5] = { &edPresetNight_, &edPresetRead_, &edPresetWork_, &edPresetGame_, &edPresetDay_ };
    const int pVals[5] = { cfg_.presets.night, cfg_.presets.reading, cfg_.presets.work, cfg_.presets.gaming, cfg_.presets.day };
    for (int i = 0; i < 5; ++i) {
        const int px = x0 + i * S(104);
        AddCtrl(0, L"STATIC", pLbls[i], WS_CHILD | WS_VISIBLE | SS_LEFT, px, y + S(3), S(42), S(18));
        *pEdits[i] = AddCtrl(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, px + S(44), y, S(46), S(23));
        SetEditInt(*pEdits[i], pVals[i]);
    }
    AddCtrl(0, L"BUTTON", L"Save", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x0 + S(524), y, S(86), S(24), IDC_BTN_SAVE_PRESETS);
    y += S(28);
    for (int i = 0; i < 5; ++i) {
        const wchar_t* applyNames[5] = { L"Apply Night", L"Apply Read", L"Apply Work", L"Apply Game", L"Apply Day" };
        AddCtrl(0, L"BUTTON", applyNames[i], WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                x0 + i * S(104), y, S(96), S(24), IDC_BTN_PRESET_BASE + i);
    }
    y += S(34);

    // Custom Multi-Monitor Profiles + Import/Export
    AddCtrl(0, L"STATIC", L"Custom Monitor Profiles (Capture, Apply, Import / Export)", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y, S(600), S(18), 0, true);
    y += S(22);

    lbProfiles_ = AddCtrl(0, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY,
                          x0, y, S(340), S(150));
    for (const auto& prof : cfg_.profiles) {
        SendMessageW(lbProfiles_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(prof.name.c_str()));
    }

    const int rx = x0 + S(354);
    AddCtrl(0, L"STATIC", L"Profile Name:", WS_CHILD | WS_VISIBLE | SS_LEFT, rx, y, S(120), S(18));
    edProfileName_ = AddCtrl(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, rx, y + S(20), S(256), S(24));

    AddCtrl(0, L"BUTTON", L"Save Current as Profile", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, rx, y + S(50), S(256), S(26), IDC_BTN_PROF_SAVE);
    AddCtrl(0, L"BUTTON", L"Apply Selected",          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, rx, y + S(82), S(124), S(26), IDC_BTN_PROF_APPLY);
    AddCtrl(0, L"BUTTON", L"Delete",                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, rx + S(132), y + S(82), S(124), S(26), IDC_BTN_PROF_DELETE);
    AddCtrl(0, L"BUTTON", L"Import INI...",           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, rx, y + S(114), S(124), S(26), IDC_BTN_PROF_IMPORT);
    AddCtrl(0, L"BUTTON", L"Export INI...",           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, rx + S(132), y + S(114), S(124), S(26), IDC_BTN_PROF_EXPORT);

    PopulateProfileMonitorFields();
}

void ControlCenterWindow::PopulateProfileMonitorFields() {
    if (activeTab_ != 2) return;
    const auto* mon = SelectedMonitor();
    if (!mon) return;

    const auto* st = cfg_.FindMonitorState(mon->id);
    SetWindowTextW(edCustomName_, (st ? st->customName : mon->customName).c_str());
    SetEditInt(edMinBr_, st ? st->minBrightness : mon->minBrightness);
    SetEditInt(edMaxBr_, st ? st->maxBrightness : mon->maxBrightness);
    SendMessageW(chkCtrlEnabled_, BM_SETCHECK, (st ? st->controlEnabled : mon->controlEnabled) ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkSyncMaster_,  BM_SETCHECK, (st ? st->syncSelected   : mon->syncSelected)   ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkHideMon_,     BM_SETCHECK, (st ? st->hidden         : mon->hidden)         ? BST_CHECKED : BST_UNCHECKED, 0);
}

void ControlCenterWindow::BuildTabPower() {
    auto S = [&](int px) { return ScaleDpi(px, dpi_); };
    const int x0 = S(26);
    int y = S(78);

    // 1. Monitor Power Section
    AddCtrl(0, L"STATIC", L"Monitor Power Management (Independent Timer)", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y, S(600), S(18), 0, true);
    y += S(22);

    AddCtrl(0, L"BUTTON", L"Turn Off All Monitors Now", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            x0, y, S(184), S(26), IDC_BTN_MON_OFF_ALL);
    btnMonOffSingle_ = AddCtrl(0, L"BUTTON", L"Turn Off Selected Monitor (VCP 0xD6)", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                               x0 + S(192), y, S(240), S(26), IDC_BTN_MON_OFF_ONE);
    AddCtrl(0, L"BUTTON", L"Cancel Timer", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            x0 + S(440), y, S(110), S(26), IDC_BTN_MON_CANCEL);
    y += S(32);

    // Quick presets row (5..240 min)
    AddCtrl(0, L"STATIC", L"Quick:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y + S(4), S(46), S(18));
    for (int i = 0; i < 8; ++i) {
        wchar_t lbl[16]{};
        wsprintfW(lbl, L"%um", kQuickPresetMins[i]);
        AddCtrl(0, L"BUTTON", lbl, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                x0 + S(50) + i * S(68), y, S(62), S(24), IDC_BTN_MON_QUICK_BASE + i);
    }
    y += S(30);

    // Custom duration + Clock time
    AddCtrl(0, L"STATIC", L"Duration H:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y + S(3), S(74), S(18));
    edMonHours_ = AddCtrl(0, L"EDIT", L"0", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(76), y, S(36), S(22));
    AddCtrl(0, L"STATIC", L"M:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0 + S(118), y + S(3), S(20), S(18));
    edMonMins_ = AddCtrl(0, L"EDIT", L"10", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(140), y, S(36), S(22));
    AddCtrl(0, L"BUTTON", L"Start", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x0 + S(182), y, S(56), S(23), IDC_BTN_MON_START_DUR);

    AddCtrl(0, L"STATIC", L"Clock:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0 + S(254), y + S(3), S(42), S(18));
    edMonClkH_ = AddCtrl(0, L"EDIT", L"23", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(298), y, S(34), S(22));
    AddCtrl(0, L"STATIC", L":", WS_CHILD | WS_VISIBLE | SS_CENTER, x0 + S(334), y + S(3), S(10), S(18));
    edMonClkM_ = AddCtrl(0, L"EDIT", L"00", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(346), y, S(34), S(22));
    chkMonDaily_ = AddCtrl(0, L"BUTTON", L"Daily", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0 + S(388), y + S(1), S(58), S(20), 0, false, true);
    AddCtrl(0, L"BUTTON", L"Schedule", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x0 + S(452), y, S(76), S(23), IDC_BTN_MON_START_CLK);
    y += S(28);

    AddCtrl(0, L"STATIC", L"Inactivity Auto-Off (min, 0=Off):", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y + S(3), S(196), S(18));
    edInactivityMins_ = AddCtrl(0, L"EDIT", L"0", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(200), y, S(46), S(22));
    SetEditInt(edInactivityMins_, cfg_.power.inactivityOffMinutes);
    AddCtrl(0, L"BUTTON", L"Apply", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x0 + S(252), y, S(64), S(23), IDC_BTN_INACTIVITY_SET);

    lblMonTimerStatus_ = AddCtrl(0, L"STATIC", L"Monitor Timer: Idle", WS_CHILD | WS_VISIBLE | SS_LEFT, x0 + S(330), y + S(3), S(280), S(18), 0, true);
    y += S(38);

    // 2. PC Power Section
    AddCtrl(0, L"STATIC", L"PC Power Management (Simultaneous Independent Timer)", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y, S(600), S(18), 0, true);
    y += S(22);

    AddCtrl(0, L"STATIC", L"Action:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y + S(4), S(52), S(18));
    cbPcAction_ = AddCtrl(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                          x0 + S(56), y, S(160), S(160), 0, false, false, true);
    SendMessageW(cbPcAction_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Shutdown"));
    SendMessageW(cbPcAction_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Restart"));
    SendMessageW(cbPcAction_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Sleep"));
    SendMessageW(cbPcAction_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(PowerManager::IsHibernateSupported() ? L"Hibernate" : L"Hibernate (Unavailable)"));
    SendMessageW(cbPcAction_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Lock Windows"));
    SendMessageW(cbPcAction_, CB_SETCURSEL, 0, 0);

    AddCtrl(0, L"BUTTON", L"Execute Now",     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x0 + S(226), y, S(104), S(25), IDC_BTN_PC_RUN_NOW);
    AddCtrl(0, L"BUTTON", L"Cancel PC Timer", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x0 + S(338), y, S(124), S(25), IDC_BTN_PC_CANCEL);
    y += S(32);

    AddCtrl(0, L"STATIC", L"Quick:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y + S(4), S(46), S(18));
    for (int i = 0; i < 8; ++i) {
        wchar_t lbl[16]{};
        wsprintfW(lbl, L"%um", kQuickPresetMins[i]);
        AddCtrl(0, L"BUTTON", lbl, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                x0 + S(50) + i * S(68), y, S(62), S(24), IDC_BTN_PC_QUICK_BASE + i);
    }
    y += S(30);

    AddCtrl(0, L"STATIC", L"Duration H:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y + S(3), S(74), S(18));
    edPcHours_ = AddCtrl(0, L"EDIT", L"2", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(76), y, S(36), S(22));
    AddCtrl(0, L"STATIC", L"M:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0 + S(118), y + S(3), S(20), S(18));
    edPcMins_ = AddCtrl(0, L"EDIT", L"0", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(140), y, S(36), S(22));
    AddCtrl(0, L"BUTTON", L"Start", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x0 + S(182), y, S(56), S(23), IDC_BTN_PC_START_DUR);

    AddCtrl(0, L"STATIC", L"Clock:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0 + S(254), y + S(3), S(42), S(18));
    edPcClkH_ = AddCtrl(0, L"EDIT", L"01", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(298), y, S(34), S(22));
    AddCtrl(0, L"STATIC", L":", WS_CHILD | WS_VISIBLE | SS_CENTER, x0 + S(334), y + S(3), S(10), S(18));
    edPcClkM_ = AddCtrl(0, L"EDIT", L"00", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(346), y, S(34), S(22));
    chkPcDaily_ = AddCtrl(0, L"BUTTON", L"Daily", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0 + S(388), y + S(1), S(58), S(20), 0, false, true);
    AddCtrl(0, L"BUTTON", L"Schedule", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x0 + S(452), y, S(76), S(23), IDC_BTN_PC_START_CLK);
    y += S(30);

    chkWarnBefore_ = AddCtrl(0, L"BUTTON", L"Notify & countdown before Shutdown / Restart (sec):",
                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0, y + S(2), S(320), S(20), 0, false, true);
    SendMessageW(chkWarnBefore_, BM_SETCHECK, cfg_.power.notifyBeforeAction ? BST_CHECKED : BST_UNCHECKED, 0);
    edWarnSecs_ = AddCtrl(0, L"EDIT", L"60", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(324), y, S(46), S(22));
    SetEditInt(edWarnSecs_, cfg_.power.pcWarningSeconds);
    AddCtrl(0, L"BUTTON", L"Save Prefs", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x0 + S(378), y, S(84), S(23), IDC_BTN_PWR_SAVE_PREFS);
    y += S(28);

    lblPcTimerStatus_ = AddCtrl(0, L"STATIC", L"PC Timer: Idle", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y, S(600), S(20), 0, true);

    UpdatePowerCountdownLabels();
    // 1-second UI countdown refresh ONLY while Power Manager tab is open (killed on tab switch / close!)
    SetTimer(hwnd_, kPowerUiTimerId, 1000, nullptr);
}

void ControlCenterWindow::UpdatePowerCountdownLabels() {
    if (activeTab_ != 3 || !powerMgr_) return;

    if (lblMonTimerStatus_) {
        const auto& mt = powerMgr_->MonitorTimer();
        if (mt.active) {
            const std::wstring rem = PowerManager::FormatRemaining(powerMgr_->MonitorRemainingSeconds());
            wchar_t buf[128]{};
            wsprintfW(buf, L"Monitor Timer: %s remaining%s", rem.c_str(), mt.recurringDaily ? L" (Daily)" : L"");
            SetWindowTextW(lblMonTimerStatus_, buf);
        } else {
            SetWindowTextW(lblMonTimerStatus_, L"Monitor Timer: Idle");
        }
    }

    if (lblPcTimerStatus_) {
        const auto& pt = powerMgr_->PcTimer();
        if (pt.active) {
            const std::wstring rem = PowerManager::FormatRemaining(powerMgr_->PcRemainingSeconds());
            wchar_t buf[160]{};
            wsprintfW(buf, L"PC Timer: %s in %s%s", PcPowerActionLabel(pt.pcAction), rem.c_str(), pt.recurringDaily ? L" (Daily)" : L"");
            SetWindowTextW(lblPcTimerStatus_, buf);
        } else {
            SetWindowTextW(lblPcTimerStatus_, L"PC Timer: Idle");
        }
    }
}

void ControlCenterWindow::BuildTabAppSettings() {
    auto S = [&](int px) { return ScaleDpi(px, dpi_); };
    const int x0 = S(26);
    int y = S(80);

    AddCtrl(0, L"STATIC", L"Eco Mode, Startup & Appearance", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y, S(580), S(18), 0, true);
    y += S(22);

    chkEcoMode_        = AddCtrl(0, L"BUTTON", L"Eco Mode (Ultra Low Resource: disables Acrylic, smooth fade & auto-sync)", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0, y, S(580), S(20), 0, true, true); y += S(23);
    chkStartup_        = AddCtrl(0, L"BUTTON", L"Run Brightness Mini at Windows startup (current user, minimized to tray)", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0, y, S(580), S(20), 0, false, true); y += S(22);
    chkRestoreStartup_ = AddCtrl(0, L"BUTTON", L"Restore remembered brightness on startup",                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0, y, S(300), S(20), 0, false, true);
    chkRestoreResume_  = AddCtrl(0, L"BUTTON", L"Restore brightness after sleep / wake",                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0 + S(310), y, S(280), S(20), 0, false, true); y += S(22);
    chkSmoothFade_     = AddCtrl(0, L"BUTTON", L"Smooth fade transitions on presets",                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0, y, S(300), S(20), 0, false, true);
    chkSyncOpen_       = AddCtrl(0, L"BUTTON", L"Sync hardware buttons on popup open",                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0 + S(310), y, S(280), S(20), 0, false, true); y += S(22);
    chkAcrylic_        = AddCtrl(0, L"BUTTON", L"Windows 11 Acrylic translucency",                                          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0, y, S(300), S(20), 0, false, true);
    chkSoftDim_        = AddCtrl(0, L"BUTTON", L"Software dimming below hardware minimum",                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0 + S(310), y, S(280), S(20), 0, false, true); y += S(22);
    chkHotkeysEn_      = AddCtrl(0, L"BUTTON", L"Enable global keyboard shortcuts",                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0, y, S(240), S(20), 0, false, true);

    AddCtrl(0, L"STATIC", L"Key step %:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0 + S(260), y + S(2), S(74), S(18));
    edStep_ = AddCtrl(0, L"EDIT", L"5", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(338), y, S(44), S(22));
    AddCtrl(0, L"STATIC", L"Wheel step %:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0 + S(400), y + S(2), S(90), S(18));
    edWheel_ = AddCtrl(0, L"EDIT", L"5", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(494), y, S(44), S(22));
    y += S(28);

    // f.lux Warmth Auto-Schedule row
    AddCtrl(0, L"STATIC", L"Warmth (f.lux) Auto Schedule", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y, S(580), S(18), 0, true);
    y += S(21);
    chkFluxAuto_ = AddCtrl(0, L"BUTTON", L"Auto Warmth", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x0, y + S(1), S(104), S(20), 0, false, true);
    AddCtrl(0, L"STATIC", L"Sunset:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0 + S(108), y + S(3), S(48), S(18));
    edFluxSetH_ = AddCtrl(0, L"EDIT", L"20", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(156), y, S(28), S(22));
    AddCtrl(0, L"STATIC", L":", WS_CHILD | WS_VISIBLE | SS_CENTER, x0 + S(185), y + S(3), S(8), S(18));
    edFluxSetM_ = AddCtrl(0, L"EDIT", L"00", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(194), y, S(28), S(22));
    AddCtrl(0, L"STATIC", L"Sunrise:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0 + S(232), y + S(3), S(52), S(18));
    edFluxRiseH_ = AddCtrl(0, L"EDIT", L"07", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(286), y, S(28), S(22));
    AddCtrl(0, L"STATIC", L":", WS_CHILD | WS_VISIBLE | SS_CENTER, x0 + S(315), y + S(3), S(8), S(18));
    edFluxRiseM_ = AddCtrl(0, L"EDIT", L"00", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(324), y, S(28), S(22));
    AddCtrl(0, L"STATIC", L"Night K:", WS_CHILD | WS_VISIBLE | SS_LEFT, x0 + S(364), y + S(3), S(54), S(18));
    edFluxNightK_ = AddCtrl(0, L"EDIT", L"3200", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_RIGHT, x0 + S(420), y, S(54), S(22));
    y += S(28);

    AddCtrl(0, L"STATIC", L"Global Keyboard Shortcuts", WS_CHILD | WS_VISIBLE | SS_LEFT, x0, y, S(580), S(18), 0, true);
    y += S(21);

    auto addHkRow = [&](const wchar_t* lbl, int rx, int ry, HWND& outCtrl, const HotkeyBinding& hk) {
        AddCtrl(0, L"STATIC", lbl, WS_CHILD | WS_VISIBLE | SS_LEFT, rx, ry + S(3), S(120), S(18));
        outCtrl = AddCtrl(0, HOTKEY_CLASSW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER, rx + S(124), ry, S(164), S(22));
        if (hk.enabled && hk.vk != 0) {
            SendMessageW(outCtrl, HKM_SETHOTKEY, MAKEWORD(static_cast<BYTE>(hk.vk & 0xFF), ModFlagsToHotkeyCtrl(hk.modifiers)), 0);
        }
    };

    addHkRow(L"Brightness Up:",   x0,          y,         hkUp_,      cfg_.hkBrightnessUp);
    addHkRow(L"Brightness Down:", x0 + S(310), y,         hkDown_,    cfg_.hkBrightnessDown);
    addHkRow(L"Preset Night:",    x0,          y + S(26), hkNight_,   cfg_.hkPresetNight);
    addHkRow(L"Preset Work:",     x0 + S(310), y + S(26), hkWork_,    cfg_.hkPresetWork);
    addHkRow(L"Preset Day:",      x0,          y + S(52), hkDay_,     cfg_.hkPresetDay);
    addHkRow(L"Dim Recovery:",    x0 + S(310), y + S(52), hkRecover_, cfg_.hkRecoverDimming);
    y += S(84);

    AddCtrl(0, L"BUTTON", L"Reset Defaults",    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,    x0,          y, S(124), S(28), IDC_BTN_APP_DEFAULTS);
    AddCtrl(0, L"BUTTON", L"Save App Settings", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, x0 + S(366), y, S(136), S(28), IDC_BTN_APP_SAVE);
    AddCtrl(0, L"BUTTON", L"Close",             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,    x0 + S(510), y, S(94),  S(28), IDC_BTN_APP_CLOSE);

    SendMessageW(chkEcoMode_,        BM_SETCHECK, cfg_.ecoMode ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkFluxAuto_,       BM_SETCHECK, cfg_.flux.autoSchedule ? BST_CHECKED : BST_UNCHECKED, 0);
    SetEditInt(edFluxSetH_,   cfg_.flux.sunsetHour);
    SetEditInt(edFluxSetM_,   cfg_.flux.sunsetMinute);
    SetEditInt(edFluxRiseH_,  cfg_.flux.sunriseHour);
    SetEditInt(edFluxRiseM_,  cfg_.flux.sunriseMinute);
    SetEditInt(edFluxNightK_, cfg_.flux.nightKelvin);
    SendMessageW(chkStartup_,        BM_SETCHECK, cfg_.runAtStartup ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkRestoreStartup_, BM_SETCHECK, cfg_.restoreOnStartup ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkRestoreResume_,  BM_SETCHECK, cfg_.restoreOnResume ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkSmoothFade_,     BM_SETCHECK, cfg_.smoothTransitions ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkSyncOpen_,       BM_SETCHECK, cfg_.syncOnPopupOpen ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkAcrylic_,        BM_SETCHECK, cfg_.enableTransparency ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkSoftDim_,        BM_SETCHECK, cfg_.enableSoftwareDimming ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkHotkeysEn_,      BM_SETCHECK, cfg_.hotkeysEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SetEditInt(edStep_, cfg_.stepSize);
    SetEditInt(edWheel_, cfg_.wheelStep);
}

void ControlCenterWindow::HandleExportDiagnosticReport() {
    const auto* mon = SelectedMonitor();
    if (!mon) return;

    wchar_t filePath[MAX_PATH] = L"monitor_capability_report.md";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Markdown Report (*.md)\0*.md\0Text File (*.txt)\0*.txt\0";
    ofn.lpstrFile = filePath;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"md";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return;

    const std::string report = GenerateCapabilityReport(*mon, currentCaps_);
    HANDLE h = CreateFileW(filePath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, report.data(), static_cast<DWORD>(report.size()), &written, nullptr);
        CloseHandle(h);
        MessageBoxW(hwnd_, L"Monitor diagnostic capability report exported successfully.", L"Export Complete", MB_OK | MB_ICONINFORMATION);
    }
}

void ControlCenterWindow::HandleExportProfile() {
    if (!lbProfiles_) return;
    const int sel = static_cast<int>(SendMessageW(lbProfiles_, LB_GETCURSEL, 0, 0));
    if (sel < 0 || sel >= static_cast<int>(cfg_.profiles.size())) {
        MessageBoxW(hwnd_, L"Select a custom profile to export first.", L"Export Profile", MB_OK | MB_ICONINFORMATION);
        return;
    }

    wchar_t filePath[MAX_PATH] = L"monitor_profile.ini";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Profile INI (*.ini)\0*.ini\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = filePath;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"ini";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return;

    if (ExportProfileToFile(filePath, cfg_.profiles[sel])) {
        MessageBoxW(hwnd_, L"Profile exported successfully.", L"Export Profile", MB_OK | MB_ICONINFORMATION);
    }
}

void ControlCenterWindow::HandleImportProfile() {
    wchar_t filePath[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Profile INI (*.ini)\0*.ini\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = filePath;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return;

    MonitorProfile imported;
    if (!ImportProfileFromFile(filePath, imported)) {
        MessageBoxW(hwnd_, L"Could not parse profile file.", L"Import Profile", MB_OK | MB_ICONWARNING);
        return;
    }

    bool replaced = false;
    for (auto& p : cfg_.profiles) {
        if (p.name == imported.name) { p = imported; replaced = true; break; }
    }
    if (!replaced) {
        cfg_.profiles.push_back(imported);
    }
    if (callbacks_.onConfigSaved) callbacks_.onConfigSaved(cfg_);
    if (lbProfiles_) {
        SendMessageW(lbProfiles_, LB_RESETCONTENT, 0, 0);
        for (const auto& p : cfg_.profiles) {
            SendMessageW(lbProfiles_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(p.name.c_str()));
        }
    }
}

void ControlCenterWindow::OnMonitorsUpdated(const std::vector<MonitorInfo>& monitors, const AppConfig& cfg) {
    monitors_ = monitors;
    cfg_ = cfg;
    if (!hwnd_) return;
    RefreshMonitorSelector();
    if (activeTab_ == 0) RefreshRemoteHardwareSummary();
    else if (activeTab_ == 1) PopulateDisplayModeControls();
    else if (activeTab_ == 2) PopulateProfileMonitorFields();
}

void ControlCenterWindow::OnCapabilitiesReady() {
    if (!hwnd_ || !worker_) return;
    if (const auto* mon = SelectedMonitor()) {
        if (worker_->GetCapabilitiesSnapshot(mon->id, currentCaps_)) {
            if (activeTab_ == 0) PopulateDynamicVcpControls();
        }
    }
}

void ControlCenterWindow::OnSnapshotReady() {
    if (activeTab_ == 0 && btnRestoreSnap_ && worker_) {
        if (const auto* mon = SelectedMonitor()) {
            EnableWindow(btnRestoreSnap_, worker_->HasSnapshot(mon->id) ? TRUE : FALSE);
        }
    }
}

LRESULT CALLBACK ControlCenterWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    ControlCenterWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<ControlCenterWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<ControlCenterWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->HandleMessage(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT ControlCenterWindow::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            CreateBaseLayout();
            return 0;

        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, theme_.textPrimary);
            SetBkColor(hdc, theme_.bg);
            return reinterpret_cast<LRESULT>(bgBrush_);
        }

        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, theme_.textPrimary);
            SetBkColor(hdc, theme_.cardBg);
            return reinterpret_cast<LRESULT>(editBrush_);
        }

        case WM_ERASEBKGND: {
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            FillRect(reinterpret_cast<HDC>(wp), &rc, bgBrush_);
            return 1;
        }

        case WM_NOTIFY: {
            const auto* nm = reinterpret_cast<const NMHDR*>(lp);
            if (nm && nm->idFrom == IDC_TAB_MAIN && nm->code == TCN_SELCHANGE) {
                SwitchTab(TabCtrl_GetCurSel(tabCtrl_));
                return 0;
            }
            break;
        }

        case WM_HSCROLL: {
            HWND slider = reinterpret_cast<HWND>(lp);
            if (activeTab_ == 0 && slider) {
                const auto* mon = SelectedMonitor();
                for (const auto& w : vcpWidgets_) {
                    if (w.isSlider && w.control == slider && mon) {
                        const uint32_t pos = static_cast<uint32_t>(SendMessageW(slider, TBM_GETPOS, 0, 0));
                        wchar_t vb[16]{};
                        wsprintfW(vb, w.code == vcp::kBrightness ? L"%u%%" : L"%u", pos);
                        if (w.valueLabel) SetWindowTextW(w.valueLabel, vb);
                        if (callbacks_.onWriteVcp) {
                            callbacks_.onWriteVcp(mon->id, w.code, pos, false);
                        }
                        return 0;
                    }
                }
            }
            break;
        }

        case WM_TIMER:
            if (wp == kPowerUiTimerId) {
                UpdatePowerCountdownLabels();
                return 0;
            }
            break;

        case WM_COMMAND: {
            const int id = LOWORD(wp);
            const int code = HIWORD(wp);

            if (id == IDC_CB_MONITOR_SEL && code == CBN_SELCHANGE) {
                const int sel = static_cast<int>(SendMessageW(cbMonSel_, CB_GETCURSEL, 0, 0));
                if (sel >= 0 && sel < static_cast<int>(monitors_.size())) {
                    selectedMonitorIdx_ = sel;
                    currentCaps_ = MonitorCapabilitySet{};
                    if (activeTab_ == 0) {
                        SwitchTab(0); // Rebuilds Virtual Remote for newly selected monitor
                    } else if (activeTab_ == 1) {
                        PopulateDisplayModeControls();
                    } else if (activeTab_ == 2) {
                        PopulateProfileMonitorFields();
                    }
                }
                return 0;
            }

            // Dynamic VCP combo selection in Tab 0
            if (activeTab_ == 0 && id >= IDC_VCP_WIDGET_BASE && id < IDC_VCP_WIDGET_BASE + 64 && code == CBN_SELCHANGE) {
                const auto* mon = SelectedMonitor();
                for (const auto& w : vcpWidgets_) {
                    if (!w.isSlider && w.controlId == id && mon) {
                        const int sel = static_cast<int>(SendMessageW(w.control, CB_GETCURSEL, 0, 0));
                        if (sel >= 0 && sel < static_cast<int>(w.comboValues.size())) {
                            const uint32_t targetVal = w.comboValues[sel];
                            if (w.code == vcp::kInputSource) {
                                const int r = MessageBoxW(
                                    hwnd_,
                                    L"Switch this monitor's input source?\n\nWarning: Switching to another input will make this monitor unreachable via DDC/CI from this PC until switched back.",
                                    L"Confirm Input Switch", MB_YESNO | MB_ICONWARNING);
                                if (r != IDYES) { PopulateDynamicVcpControls(); return 0; }
                                if (callbacks_.onCaptureSnapshot) callbacks_.onCaptureSnapshot(mon->id);
                            } else if (w.code == vcp::kPowerMode && targetVal != 0x01) {
                                const int r = MessageBoxW(
                                    hwnd_,
                                    L"Change monitor hardware power state?\n\nNote: Some monitors cannot be woken via DDC/CI after hardware Power Off (0x05) and may require pressing the physical power button.",
                                    L"Confirm Monitor Power State", MB_YESNO | MB_ICONWARNING);
                                if (r != IDYES) { PopulateDynamicVcpControls(); return 0; }
                                if (callbacks_.onCaptureSnapshot) callbacks_.onCaptureSnapshot(mon->id);
                            }
                            if (callbacks_.onWriteVcp) callbacks_.onWriteVcp(mon->id, w.code, targetVal, true);
                        }
                        return 0;
                    }
                }
            }

            // Tab 0 buttons
            if (id == IDC_BTN_REFRESH_CAPS) {
                if (const auto* mon = SelectedMonitor()) {
                    if (lblRemoteStatus_) SetWindowTextW(lblRemoteStatus_, L"Probing monitor DDC/CI capabilities...");
                    if (callbacks_.onRequestCaps) callbacks_.onRequestCaps(mon->id, true);
                }
                return 0;
            }
            if (id == IDC_BTN_BACKUP_SNAP) {
                if (const auto* mon = SelectedMonitor(); mon && callbacks_.onCaptureSnapshot) {
                    callbacks_.onCaptureSnapshot(mon->id);
                }
                return 0;
            }
            if (id == IDC_BTN_RESTORE_SNAP) {
                if (const auto* mon = SelectedMonitor(); mon && callbacks_.onRestoreSnapshot) {
                    callbacks_.onRestoreSnapshot(mon->id);
                }
                return 0;
            }
            if (id == IDC_BTN_FACTORY_RESET) {
                if (const auto* mon = SelectedMonitor()) {
                    const int r = MessageBoxW(
                        hwnd_,
                        L"Reset this monitor to factory default image/color settings (VCP 0x04)?\n\nA backup snapshot of current readable settings will be captured first.",
                        L"Confirm Monitor Factory Reset", MB_YESNO | MB_ICONWARNING);
                    if (r == IDYES) {
                        if (callbacks_.onCaptureSnapshot) callbacks_.onCaptureSnapshot(mon->id);
                        if (callbacks_.onWriteVcp) callbacks_.onWriteVcp(mon->id, vcp::kFactoryReset, 1, true);
                    }
                }
                return 0;
            }
            if (id == IDC_BTN_EXPORT_REPORT) {
                HandleExportDiagnosticReport();
                return 0;
            }

            // Tab 1 (Display & Windows)
            if (id == IDC_CB_RESOLUTION && code == CBN_SELCHANGE) {
                PopulateRefreshRatesForSelectedRes();
                return 0;
            }
            if (id == IDC_BTN_APPLY_MODE) {
                HandleApplyDisplayModeWithRollback();
                return 0;
            }
            if (id == IDC_CHK_HDR) {
                if (const auto* mon = SelectedMonitor(); mon && mon->hasDisplayConfigIds) {
                    const bool en = (SendMessageW(chkHdr_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    if (!SetMonitorHdrEnabled(mon->adapterId, mon->targetId, en)) {
                        MessageBoxW(hwnd_, L"Failed to toggle HDR on this display.", L"HDR", MB_OK | MB_ICONWARNING);
                        PopulateDisplayModeControls();
                    }
                }
                return 0;
            }
            if (id == IDC_BTN_SET_PRIMARY) {
                if (const auto* mon = SelectedMonitor()) {
                    if (SetPrimaryDisplaySafe(mon->deviceName)) {
                        if (callbacks_.onDisplayTopologyChanged) callbacks_.onDisplayTopologyChanged();
                    } else {
                        MessageBoxW(hwnd_, L"Could not switch primary display.", L"Primary Display", MB_OK | MB_ICONWARNING);
                    }
                }
                return 0;
            }
            if (id == IDC_BTN_OPEN_SCALING) {
                OpenWindowsDisplayScalingSettings();
                return 0;
            }

            // Tab 2 (Profiles & Limits)
            if (id == IDC_BTN_SAVE_MON_PREFS) {
                if (const auto* mon = SelectedMonitor()) {
                    wchar_t nb[128]{};
                    GetWindowTextW(edCustomName_, nb, ARRAYSIZE(nb));
                    const int minB = ClampBrightness(ReadEditInt(edMinBr_, 0));
                    const int maxB = std::max(minB, ClampBrightness(ReadEditInt(edMaxBr_, 100)));
                    const bool ctrlEn = (SendMessageW(chkCtrlEnabled_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    const bool syncM  = (SendMessageW(chkSyncMaster_,  BM_GETCHECK, 0, 0) == BST_CHECKED);
                    const bool hid    = (SendMessageW(chkHideMon_,     BM_GETCHECK, 0, 0) == BST_CHECKED);
                    cfg_.SetMonitorPrefs(mon->id, hid, TrimW(nb), minB, maxB, ctrlEn, syncM);
                    if (callbacks_.onConfigSaved) callbacks_.onConfigSaved(cfg_);
                    MessageBoxW(hwnd_, L"Monitor preferences and limits saved.", L"Saved", MB_OK | MB_ICONINFORMATION);
                }
                return 0;
            }
            if (id == IDC_BTN_SAVE_PRESETS) {
                cfg_.presets.night   = ClampBrightness(ReadEditInt(edPresetNight_, cfg_.presets.night));
                cfg_.presets.reading = ClampBrightness(ReadEditInt(edPresetRead_,  cfg_.presets.reading));
                cfg_.presets.work    = ClampBrightness(ReadEditInt(edPresetWork_,  cfg_.presets.work));
                cfg_.presets.gaming  = ClampBrightness(ReadEditInt(edPresetGame_,  cfg_.presets.gaming));
                cfg_.presets.day     = ClampBrightness(ReadEditInt(edPresetDay_,   cfg_.presets.day));
                if (callbacks_.onConfigSaved) callbacks_.onConfigSaved(cfg_);
                return 0;
            }
            if (id >= IDC_BTN_PRESET_BASE && id < IDC_BTN_PRESET_BASE + 5) {
                if (callbacks_.onApplyPreset) callbacks_.onApplyPreset(id - IDC_BTN_PRESET_BASE);
                return 0;
            }
            if (id == IDC_BTN_PROF_SAVE) {
                wchar_t pb[64]{};
                GetWindowTextW(edProfileName_, pb, ARRAYSIZE(pb));
                std::wstring pname = TrimW(pb);
                if (pname.empty()) {
                    MessageBoxW(hwnd_, L"Enter a profile name first.", L"Save Profile", MB_OK | MB_ICONINFORMATION);
                    return 0;
                }
                MonitorProfile prof{};
                prof.name = pname;
                for (const auto& m : monitors_) {
                    ProfileMonitorEntry e{};
                    e.monitorId = m.id;
                    e.brightness = m.brightness;
                    e.softwareDim = m.softwareDim;
                    MonitorCapabilitySet mc{};
                    if (worker_ && worker_->GetCapabilitiesSnapshot(m.id, mc)) {
                        if (const auto* f = mc.FindFeature(vcp::kContrast); f && f->status == VcpCapabilityStatus::Writable) {
                            e.hasContrast = true; e.contrast = f->currentValue;
                        }
                        if (const auto* f = mc.FindFeature(vcp::kSharpness); f && f->status == VcpCapabilityStatus::Writable) {
                            e.hasSharpness = true; e.sharpness = f->currentValue;
                        }
                        if (const auto* f = mc.FindFeature(vcp::kColorTempPreset); f && f->status == VcpCapabilityStatus::Writable) {
                            e.hasColorTemp = true; e.colorTemp = f->currentValue;
                        }
                        if (const auto* f = mc.FindFeature(vcp::kSpeakerVolume); f && f->status == VcpCapabilityStatus::Writable) {
                            e.hasVolume = true; e.volume = f->currentValue;
                        }
                    }
                    prof.entries.push_back(std::move(e));
                }
                bool replaced = false;
                for (auto& existing : cfg_.profiles) {
                    if (existing.name == prof.name) { existing = prof; replaced = true; break; }
                }
                if (!replaced) cfg_.profiles.push_back(prof);
                if (callbacks_.onConfigSaved) callbacks_.onConfigSaved(cfg_);
                SendMessageW(lbProfiles_, LB_RESETCONTENT, 0, 0);
                for (const auto& p : cfg_.profiles) {
                    SendMessageW(lbProfiles_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(p.name.c_str()));
                }
                return 0;
            }
            if (id == IDC_BTN_PROF_APPLY) {
                const int sel = static_cast<int>(SendMessageW(lbProfiles_, LB_GETCURSEL, 0, 0));
                if (sel >= 0 && sel < static_cast<int>(cfg_.profiles.size()) && callbacks_.onApplyProfile) {
                    callbacks_.onApplyProfile(cfg_.profiles[sel]);
                }
                return 0;
            }
            if (id == IDC_BTN_PROF_DELETE) {
                const int sel = static_cast<int>(SendMessageW(lbProfiles_, LB_GETCURSEL, 0, 0));
                if (sel >= 0 && sel < static_cast<int>(cfg_.profiles.size())) {
                    cfg_.profiles.erase(cfg_.profiles.begin() + sel);
                    if (callbacks_.onConfigSaved) callbacks_.onConfigSaved(cfg_);
                    SendMessageW(lbProfiles_, LB_DELETESTRING, static_cast<WPARAM>(sel), 0);
                }
                return 0;
            }
            if (id == IDC_BTN_PROF_IMPORT) { HandleImportProfile(); return 0; }
            if (id == IDC_BTN_PROF_EXPORT) { HandleExportProfile(); return 0; }

            // Tab 3 (Power Manager)
            if (powerMgr_) {
                auto selectedPcAction = [&]() -> PcPowerAction {
                    const int s = static_cast<int>(SendMessageW(cbPcAction_, CB_GETCURSEL, 0, 0));
                    switch (s) {
                        case 0: return PcPowerAction::Shutdown;
                        case 1: return PcPowerAction::Restart;
                        case 2: return PcPowerAction::Sleep;
                        case 3: return PcPowerAction::Hibernate;
                        case 4: return PcPowerAction::Lock;
                        default: return PcPowerAction::None;
                    }
                };
                if (id == IDC_BTN_MON_OFF_ALL) {
                    powerMgr_->TurnOffAllMonitorsNow(300);
                    return 0;
                }
                if (id == IDC_BTN_MON_OFF_ONE) {
                    if (const auto* mon = SelectedMonitor()) {
                        const int r = MessageBoxW(
                            hwnd_,
                            L"Put the selected monitor into hardware Standby (VCP 0xD6 = 0x04)?\nYour PC and other monitors will keep running.",
                            L"Turn Off Selected Monitor", MB_YESNO | MB_ICONQUESTION);
                        if (r == IDYES && callbacks_.onWriteVcp) {
                            callbacks_.onWriteVcp(mon->id, vcp::kPowerMode, 0x04, true);
                        }
                    }
                    return 0;
                }
                if (id >= IDC_BTN_MON_QUICK_BASE && id < IDC_BTN_MON_QUICK_BASE + 8) {
                    powerMgr_->ScheduleMonitorOffDuration(kQuickPresetMins[id - IDC_BTN_MON_QUICK_BASE]);
                    UpdatePowerCountdownLabels();
                    return 0;
                }
                if (id == IDC_BTN_MON_START_DUR) {
                    const uint32_t mins = static_cast<uint32_t>(std::max(0, ReadEditInt(edMonHours_, 0)) * 60 +
                                                                std::max(0, ReadEditInt(edMonMins_, 10)));
                    if (mins > 0) powerMgr_->ScheduleMonitorOffDuration(mins);
                    UpdatePowerCountdownLabels();
                    return 0;
                }
                if (id == IDC_BTN_MON_START_CLK) {
                    const int h = std::clamp(ReadEditInt(edMonClkH_, 23), 0, 23);
                    const int m = std::clamp(ReadEditInt(edMonClkM_, 0), 0, 59);
                    const bool daily = (SendMessageW(chkMonDaily_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    powerMgr_->ScheduleMonitorOffClock(h, m, daily);
                    UpdatePowerCountdownLabels();
                    return 0;
                }
                if (id == IDC_BTN_MON_CANCEL) {
                    powerMgr_->CancelMonitorTimer();
                    UpdatePowerCountdownLabels();
                    return 0;
                }
                if (id == IDC_BTN_INACTIVITY_SET) {
                    cfg_.power.inactivityOffMinutes = std::clamp(ReadEditInt(edInactivityMins_, 0), 0, 720);
                    powerMgr_->SetInactivityMonitorOffMinutes(cfg_.power.inactivityOffMinutes);
                    if (callbacks_.onConfigSaved) callbacks_.onConfigSaved(cfg_);
                    return 0;
                }
                if (id == IDC_BTN_PC_RUN_NOW) {
                    const PcPowerAction act = selectedPcAction();
                    if (act == PcPowerAction::Hibernate && !PowerManager::IsHibernateSupported()) {
                        MessageBoxW(hwnd_, L"Hibernate is not enabled on this Windows system.", L"Hibernate Unavailable", MB_OK | MB_ICONWARNING);
                        return 0;
                    }
                    powerMgr_->ExecutePcActionNow(act, false);
                    return 0;
                }
                if (id >= IDC_BTN_PC_QUICK_BASE && id < IDC_BTN_PC_QUICK_BASE + 8) {
                    powerMgr_->SchedulePcActionDuration(selectedPcAction(), kQuickPresetMins[id - IDC_BTN_PC_QUICK_BASE]);
                    UpdatePowerCountdownLabels();
                    return 0;
                }
                if (id == IDC_BTN_PC_START_DUR) {
                    const uint32_t mins = static_cast<uint32_t>(std::max(0, ReadEditInt(edPcHours_, 0)) * 60 +
                                                                std::max(0, ReadEditInt(edPcMins_, 0)));
                    if (mins > 0) powerMgr_->SchedulePcActionDuration(selectedPcAction(), mins);
                    UpdatePowerCountdownLabels();
                    return 0;
                }
                if (id == IDC_BTN_PC_START_CLK) {
                    const int h = std::clamp(ReadEditInt(edPcClkH_, 1), 0, 23);
                    const int m = std::clamp(ReadEditInt(edPcClkM_, 0), 0, 59);
                    const bool daily = (SendMessageW(chkPcDaily_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    powerMgr_->SchedulePcActionClock(selectedPcAction(), h, m, daily);
                    UpdatePowerCountdownLabels();
                    return 0;
                }
                if (id == IDC_BTN_PC_CANCEL) {
                    powerMgr_->CancelPcTimer();
                    UpdatePowerCountdownLabels();
                    return 0;
                }
                if (id == IDC_BTN_PWR_SAVE_PREFS) {
                    cfg_.power.notifyBeforeAction = (SendMessageW(chkWarnBefore_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    cfg_.power.pcWarningSeconds = std::clamp(ReadEditInt(edWarnSecs_, 60), 5, 300);
                    powerMgr_->SetPreferences(cfg_.power);
                    if (callbacks_.onConfigSaved) callbacks_.onConfigSaved(cfg_);
                    return 0;
                }
            }

            // Tab 4 (App, Eco Mode & Hotkeys)
            if (id == IDC_BTN_APP_DEFAULTS) {
                AppConfig def;
                def.monitors = cfg_.monitors;
                def.profiles = cfg_.profiles;
                def.runAtStartup = cfg_.runAtStartup;
                cfg_ = def;
                SwitchTab(4);
                return 0;
            }
            if (id == IDC_BTN_APP_SAVE) {
                cfg_.ecoMode               = (SendMessageW(chkEcoMode_,        BM_GETCHECK, 0, 0) == BST_CHECKED);
                cfg_.flux.autoSchedule     = (SendMessageW(chkFluxAuto_,       BM_GETCHECK, 0, 0) == BST_CHECKED);
                cfg_.flux.sunsetHour       = std::clamp(ReadEditInt(edFluxSetH_,   20),   0, 23);
                cfg_.flux.sunsetMinute     = std::clamp(ReadEditInt(edFluxSetM_,   0),    0, 59);
                cfg_.flux.sunriseHour      = std::clamp(ReadEditInt(edFluxRiseH_,  7),    0, 23);
                cfg_.flux.sunriseMinute    = std::clamp(ReadEditInt(edFluxRiseM_,  0),    0, 59);
                cfg_.flux.nightKelvin      = std::clamp(ReadEditInt(edFluxNightK_, 3200), 1900, 6500);
                cfg_.runAtStartup          = (SendMessageW(chkStartup_,        BM_GETCHECK, 0, 0) == BST_CHECKED);
                cfg_.restoreOnStartup      = (SendMessageW(chkRestoreStartup_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                cfg_.restoreOnResume       = (SendMessageW(chkRestoreResume_,  BM_GETCHECK, 0, 0) == BST_CHECKED);
                cfg_.smoothTransitions     = (SendMessageW(chkSmoothFade_,     BM_GETCHECK, 0, 0) == BST_CHECKED);
                cfg_.syncOnPopupOpen       = (SendMessageW(chkSyncOpen_,       BM_GETCHECK, 0, 0) == BST_CHECKED);
                cfg_.enableTransparency    = (SendMessageW(chkAcrylic_,        BM_GETCHECK, 0, 0) == BST_CHECKED);
                cfg_.enableSoftwareDimming = (SendMessageW(chkSoftDim_,        BM_GETCHECK, 0, 0) == BST_CHECKED);
                cfg_.hotkeysEnabled        = (SendMessageW(chkHotkeysEn_,      BM_GETCHECK, 0, 0) == BST_CHECKED);
                cfg_.stepSize              = std::clamp(ReadEditInt(edStep_,  5), 1, 25);
                cfg_.wheelStep             = std::clamp(ReadEditInt(edWheel_, 5), 1, 25);

                auto readHk = [](HWND ctrl, HotkeyBinding& hk) {
                    const LRESULT r = SendMessageW(ctrl, HKM_GETHOTKEY, 0, 0);
                    const BYTE vk = LOBYTE(LOWORD(r));
                    const BYTE fl = HIBYTE(LOWORD(r));
                    hk.vk = vk;
                    hk.modifiers = vk ? HotkeyCtrlToModFlags(fl) : 0;
                    hk.enabled = (vk != 0);
                };
                readHk(hkUp_,      cfg_.hkBrightnessUp);
                readHk(hkDown_,    cfg_.hkBrightnessDown);
                readHk(hkNight_,   cfg_.hkPresetNight);
                readHk(hkWork_,    cfg_.hkPresetWork);
                readHk(hkDay_,     cfg_.hkPresetDay);
                readHk(hkRecover_, cfg_.hkRecoverDimming);

                if (callbacks_.onConfigSaved) callbacks_.onConfigSaved(cfg_);
                MessageBoxW(hwnd_, L"Settings saved.", L"Brightness Mini", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            if (id == IDC_BTN_APP_CLOSE) {
                Close();
                return 0;
            }
            break;
        }

        case WM_CLOSE:
            Close();
            return 0;

        case WM_NCDESTROY:
            hwnd_ = nullptr;
            tabCtrls_.clear();
            vcpWidgets_.clear();
            if (font_)      { DeleteObject(font_);      font_ = nullptr; }
            if (fontBold_)  { DeleteObject(fontBold_);  fontBold_ = nullptr; }
            if (fontSmall_) { DeleteObject(fontSmall_); fontSmall_ = nullptr; }
            if (bgBrush_)   { DeleteObject(bgBrush_);   bgBrush_ = nullptr; }
            if (editBrush_) { DeleteObject(editBrush_); editBrush_ = nullptr; }
            if (ownerHost_) {
                PostMessageW(ownerHost_, WM_APP_SETTINGS_CLOSED, 0, 0);
            }
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace bm
