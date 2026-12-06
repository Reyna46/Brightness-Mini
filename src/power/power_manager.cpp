#include "power/power_manager.h"
#include "core/brightness_math.h"
#include "ui/theme.h"

#include <powrprof.h>
#include <algorithm>

namespace bm {

namespace {
constexpr wchar_t kWarnClassName[] = L"BrightnessMini_PowerWarnWnd";
constexpr UINT_PTR kWarnCountdownTimerId = 1;
constexpr int IDC_WARN_CANCEL = 3001;
constexpr int IDC_WARN_DELAY  = 3002;
constexpr int IDC_WARN_NOW    = 3003;

bool EnableShutdownPrivilege() {
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken)) {
        return false;
    }
    TOKEN_PRIVILEGES tkp{};
    if (!LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tkp.Privileges[0].Luid)) {
        CloseHandle(hToken);
        return false;
    }
    tkp.PrivilegeCount = 1;
    tkp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    const BOOL ok = AdjustTokenPrivileges(hToken, FALSE, &tkp, 0, nullptr, nullptr);
    const DWORD err = GetLastError();
    CloseHandle(hToken);
    return ok != FALSE && err == ERROR_SUCCESS;
}

uint64_t ClampTimerDelay(uint64_t ms) noexcept {
    // Win32 SetTimer supports up to USER_TIMER_MAXIMUM (~24.8 days); cap at 12 hours per hop for safety
    constexpr uint64_t kMaxHop = 12ULL * 3600ULL * 1000ULL;
    return std::clamp<uint64_t>(ms, 200ULL, kMaxHop);
}
} // namespace

PowerManager::~PowerManager() {
    Shutdown();
}

void PowerManager::Initialize(HWND hostHwnd, HINSTANCE hInst,
                              std::function<void(const std::wstring& monitorId)> onSingleMonitorOff) {
    hostHwnd_ = hostHwnd;
    hInst_ = hInst;
    onSingleMonitorOff_ = std::move(onSingleMonitorOff);
}

void PowerManager::Shutdown() noexcept {
    CloseWarningDialog();
    CancelMonitorTimer();
    CancelPcTimer();
    if (hostHwnd_) {
        KillTimer(hostHwnd_, kTimerMonitorOffDebounce);
        KillTimer(hostHwnd_, kTimerInactivity);
    }
}

void PowerManager::SetPreferences(const PowerPreferences& prefs) {
    prefs_ = prefs;
    SetInactivityMonitorOffMinutes(prefs_.inactivityOffMinutes);
}

bool PowerManager::IsHibernateSupported() noexcept {
    return IsPwrHibernateAllowed() != FALSE;
}

void PowerManager::ArmOneShotTimer(UINT_PTR timerId, uint64_t delayMs) {
    if (!hostHwnd_) return;
    KillTimer(hostHwnd_, timerId);
    SetTimer(hostHwnd_, timerId, static_cast<UINT>(ClampTimerDelay(delayMs)), nullptr);
}

void PowerManager::TurnOffAllMonitorsNow(uint32_t debounceMs) {
    if (!hostHwnd_) return;
    if (debounceMs == 0) {
        PostMessageW(HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, 2);
        return;
    }
    // Brief debounce ensures releasing the mouse click doesn't immediately wake the monitors
    KillTimer(hostHwnd_, kTimerMonitorOffDebounce);
    SetTimer(hostHwnd_, kTimerMonitorOffDebounce, debounceMs, nullptr);
}

void PowerManager::ScheduleMonitorOffDuration(uint32_t minutes, const std::wstring& singleMonitorId) {
    CancelMonitorTimer();
    if (minutes == 0) return;

    const uint64_t delayMs = static_cast<uint64_t>(minutes) * 60ULL * 1000ULL;
    monitorTimer_.active = true;
    monitorTimer_.isClockSchedule = false;
    monitorTimer_.recurringDaily = false;
    monitorTimer_.targetMonitorId = singleMonitorId;
    monitorTimer_.fireTickMs = GetTickCount64() + delayMs;
    ArmOneShotTimer(kTimerMonitorPower, delayMs);
}

void PowerManager::ScheduleMonitorOffClock(int hour, int minute, bool recurringDaily, const std::wstring& singleMonitorId) {
    CancelMonitorTimer();
    SYSTEMTIME st{};
    GetLocalTime(&st);
    const uint64_t delayMs = ComputeMsUntilClockTime(st.wHour, st.wMinute, st.wSecond, hour, minute);

    monitorTimer_.active = true;
    monitorTimer_.isClockSchedule = true;
    monitorTimer_.recurringDaily = recurringDaily;
    monitorTimer_.clockHour = std::clamp(hour, 0, 23);
    monitorTimer_.clockMinute = std::clamp(minute, 0, 59);
    monitorTimer_.targetMonitorId = singleMonitorId;
    monitorTimer_.fireTickMs = GetTickCount64() + delayMs;
    ArmOneShotTimer(kTimerMonitorPower, delayMs);
}

void PowerManager::CancelMonitorTimer() noexcept {
    if (hostHwnd_) KillTimer(hostHwnd_, kTimerMonitorPower);
    monitorTimer_ = ScheduledTimerState{};
}

void PowerManager::SchedulePcActionDuration(PcPowerAction action, uint32_t minutes) {
    CancelPcTimer();
    if (action == PcPowerAction::None || minutes == 0) return;

    const uint64_t delayMs = static_cast<uint64_t>(minutes) * 60ULL * 1000ULL;
    pcTimer_.active = true;
    pcTimer_.isClockSchedule = false;
    pcTimer_.recurringDaily = false;
    pcTimer_.pcAction = action;
    pcTimer_.fireTickMs = GetTickCount64() + delayMs;
    ArmOneShotTimer(kTimerPcPower, delayMs);
}

void PowerManager::SchedulePcActionClock(PcPowerAction action, int hour, int minute, bool recurringDaily) {
    CancelPcTimer();
    if (action == PcPowerAction::None) return;

    SYSTEMTIME st{};
    GetLocalTime(&st);
    const uint64_t delayMs = ComputeMsUntilClockTime(st.wHour, st.wMinute, st.wSecond, hour, minute);

    pcTimer_.active = true;
    pcTimer_.isClockSchedule = true;
    pcTimer_.recurringDaily = recurringDaily;
    pcTimer_.clockHour = std::clamp(hour, 0, 23);
    pcTimer_.clockMinute = std::clamp(minute, 0, 59);
    pcTimer_.pcAction = action;
    pcTimer_.fireTickMs = GetTickCount64() + delayMs;
    ArmOneShotTimer(kTimerPcPower, delayMs);
}

void PowerManager::CancelPcTimer() noexcept {
    CloseWarningDialog();
    if (hostHwnd_) KillTimer(hostHwnd_, kTimerPcPower);
    pcTimer_ = ScheduledTimerState{};
}

void PowerManager::SetInactivityMonitorOffMinutes(int minutes) {
    prefs_.inactivityOffMinutes = std::clamp(minutes, 0, 720);
    inactivityMonitorsOff_ = false;
    if (!hostHwnd_) return;
    KillTimer(hostHwnd_, kTimerInactivity);
    if (prefs_.inactivityOffMinutes > 0) {
        ArmInactivityTimer();
    }
}

void PowerManager::ArmInactivityTimer() {
    if (!hostHwnd_ || prefs_.inactivityOffMinutes <= 0) return;

    LASTINPUTINFO lii{};
    lii.cbSize = sizeof(lii);
    const uint64_t thresholdMs = static_cast<uint64_t>(prefs_.inactivityOffMinutes) * 60ULL * 1000ULL;
    uint64_t idleMs = 0;
    if (GetLastInputInfo(&lii)) {
        const DWORD now32 = GetTickCount();
        idleMs = static_cast<uint64_t>(now32 - lii.dwTime);
    }

    const uint64_t remMs = ComputeRemainingInactivityMs(thresholdMs, idleMs);
    if (remMs == 0) {
        if (!inactivityMonitorsOff_) {
            inactivityMonitorsOff_ = true;
            PerformMonitorPowerOff(L"");
        }
        // Recheck gently after full threshold period (no rapid polling!)
        ArmOneShotTimer(kTimerInactivity, thresholdMs);
    } else {
        inactivityMonitorsOff_ = false;
        ArmOneShotTimer(kTimerInactivity, remMs);
    }
}

void PowerManager::PerformMonitorPowerOff(const std::wstring& singleMonitorId) {
    if (!singleMonitorId.empty() && onSingleMonitorOff_) {
        onSingleMonitorOff_(singleMonitorId);
    } else {
        PostMessageW(HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, 2);
    }
}

bool PowerManager::ExecutePcActionNow(PcPowerAction action, bool bypassWarning) {
    if (action == PcPowerAction::None) return false;
    if (!bypassWarning && prefs_.notifyBeforeAction &&
        (action == PcPowerAction::Shutdown || action == PcPowerAction::Restart)) {
        ShowPreActionWarningDialog(action);
        return true;
    }
    return PerformPcPowerExecution(action);
}

bool PowerManager::PerformPcPowerExecution(PcPowerAction action) {
    switch (action) {
        case PcPowerAction::Lock:
            return LockWorkStation() != FALSE;
        case PcPowerAction::Sleep:
            return SetSuspendState(FALSE, FALSE, FALSE) != FALSE;
        case PcPowerAction::Hibernate:
            if (!IsHibernateSupported()) return false;
            return SetSuspendState(TRUE, FALSE, FALSE) != FALSE;
        case PcPowerAction::Shutdown:
            EnableShutdownPrivilege();
            // Never use EWX_FORCE by default so applications can prompt to save work!
            return ExitWindowsEx(EWX_SHUTDOWN | EWX_POWEROFF, SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_MINOR_OTHER) != FALSE;
        case PcPowerAction::Restart:
            EnableShutdownPrivilege();
            return ExitWindowsEx(EWX_REBOOT, SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_MINOR_OTHER) != FALSE;
        default:
            return false;
    }
}

bool PowerManager::HandleTimer(UINT_PTR timerId) {
    if (timerId == kTimerMonitorOffDebounce) {
        KillTimer(hostHwnd_, kTimerMonitorOffDebounce);
        PostMessageW(HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, 2);
        return true;
    }

    if (timerId == kTimerMonitorPower) {
        KillTimer(hostHwnd_, kTimerMonitorPower);
        if (!monitorTimer_.active) return true;
        const uint64_t now = GetTickCount64();
        if (now + 500ULL < monitorTimer_.fireTickMs) {
            // Long timer hop -> re-arm for remaining duration
            ArmOneShotTimer(kTimerMonitorPower, monitorTimer_.fireTickMs - now);
            return true;
        }
        const std::wstring targetMon = monitorTimer_.targetMonitorId;
        const bool recurring = monitorTimer_.isClockSchedule && monitorTimer_.recurringDaily;
        const int hr = monitorTimer_.clockHour;
        const int mn = monitorTimer_.clockMinute;
        CancelMonitorTimer();

        PerformMonitorPowerOff(targetMon);

        if (recurring) {
            ScheduleMonitorOffClock(hr, mn, true, targetMon);
        }
        return true;
    }

    if (timerId == kTimerPcPower) {
        KillTimer(hostHwnd_, kTimerPcPower);
        if (!pcTimer_.active) return true;
        const uint64_t now = GetTickCount64();
        if (now + 500ULL < pcTimer_.fireTickMs) {
            ArmOneShotTimer(kTimerPcPower, pcTimer_.fireTickMs - now);
            return true;
        }
        const PcPowerAction action = pcTimer_.pcAction;
        const bool recurring = pcTimer_.isClockSchedule && pcTimer_.recurringDaily;
        const int hr = pcTimer_.clockHour;
        const int mn = pcTimer_.clockMinute;
        CancelPcTimer();

        ExecutePcActionNow(action, false);

        if (recurring) {
            SchedulePcActionClock(action, hr, mn, true);
        }
        return true;
    }

    if (timerId == kTimerInactivity) {
        KillTimer(hostHwnd_, kTimerInactivity);
        ArmInactivityTimer();
        return true;
    }

    return false;
}

void PowerManager::OnSuspend() {
    CloseWarningDialog();
    if (hostHwnd_) {
        KillTimer(hostHwnd_, kTimerMonitorOffDebounce);
        KillTimer(hostHwnd_, kTimerInactivity);
    }
}

void PowerManager::OnResume() {
    const uint64_t now = GetTickCount64();

    // Safety: never trigger an expired one-shot PC shutdown/restart immediately upon waking from sleep!
    if (pcTimer_.active) {
        if (pcTimer_.isClockSchedule && pcTimer_.recurringDaily) {
            SchedulePcActionClock(pcTimer_.pcAction, pcTimer_.clockHour, pcTimer_.clockMinute, true);
        } else if (now >= pcTimer_.fireTickMs) {
            CancelPcTimer();
        } else {
            ArmOneShotTimer(kTimerPcPower, pcTimer_.fireTickMs - now);
        }
    }

    if (monitorTimer_.active) {
        if (monitorTimer_.isClockSchedule && monitorTimer_.recurringDaily) {
            ScheduleMonitorOffClock(monitorTimer_.clockHour, monitorTimer_.clockMinute, true, monitorTimer_.targetMonitorId);
        } else if (now >= monitorTimer_.fireTickMs) {
            CancelMonitorTimer();
        } else {
            ArmOneShotTimer(kTimerMonitorPower, monitorTimer_.fireTickMs - now);
        }
    }

    inactivityMonitorsOff_ = false;
    if (prefs_.inactivityOffMinutes > 0) {
        ArmInactivityTimer();
    }
}

uint64_t PowerManager::MonitorRemainingSeconds() const noexcept {
    if (!monitorTimer_.active) return 0;
    const uint64_t now = GetTickCount64();
    if (now >= monitorTimer_.fireTickMs) return 0;
    return (monitorTimer_.fireTickMs - now + 999ULL) / 1000ULL;
}

uint64_t PowerManager::PcRemainingSeconds() const noexcept {
    if (!pcTimer_.active) return 0;
    const uint64_t now = GetTickCount64();
    if (now >= pcTimer_.fireTickMs) return 0;
    return (pcTimer_.fireTickMs - now + 999ULL) / 1000ULL;
}

std::wstring PowerManager::FormatRemaining(uint64_t seconds) {
    const uint64_t h = seconds / 3600ULL;
    const uint64_t m = (seconds % 3600ULL) / 60ULL;
    const uint64_t s = seconds % 60ULL;
    wchar_t buf[32]{};
    if (h > 0) {
        wsprintfW(buf, L"%02I64u:%02I64u:%02I64u", h, m, s);
    } else {
        wsprintfW(buf, L"%02I64u:%02I64u", m, s);
    }
    return buf;
}

void PowerManager::CloseWarningDialog() noexcept {
    if (warnHwnd_) {
        HWND h = warnHwnd_;
        warnHwnd_ = nullptr;
        DestroyWindow(h);
    }
    if (warnFont_)    { DeleteObject(warnFont_);    warnFont_ = nullptr; }
    if (warnBgBrush_) { DeleteObject(warnBgBrush_); warnBgBrush_ = nullptr; }
    warnLabel_ = nullptr;
    warnAction_ = PcPowerAction::None;
    warnSecondsLeft_ = 0;
}

void PowerManager::ShowPreActionWarningDialog(PcPowerAction action) {
    CloseWarningDialog();
    warnAction_ = action;
    warnSecondsLeft_ = std::clamp(prefs_.pcWarningSeconds, 5, 300);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WarningWndProc;
    wc.hInstance = hInst_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWarnClassName;
    RegisterClassExW(&wc);

    const UINT dpi = GetEffectiveDpi(hostHwnd_);
    const auto theme = BuildThemePalette(IsAppsDarkMode());
    warnFont_ = CreateUiFont(dpi, 9, FW_NORMAL);
    warnBgBrush_ = CreateSolidBrush(theme.bg);

    const int w = ScaleDpi(380, dpi);
    const int h = ScaleDpi(156, dpi);
    const int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    warnHwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_DLGMODALFRAME,
        kWarnClassName,
        L"Brightness Mini — Scheduled Power Action",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        x, y, w, h,
        nullptr, nullptr, hInst_, this);

    if (!warnHwnd_) return;
    ApplyModernWindowChrome(warnHwnd_, theme.dark, true);

    const int pad = ScaleDpi(16, dpi);
    warnLabel_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT,
                                 pad, pad, w - pad * 2 - ScaleDpi(16, dpi), ScaleDpi(44, dpi),
                                 warnHwnd_, nullptr, hInst_, nullptr);
    SendMessageW(warnLabel_, WM_SETFONT, reinterpret_cast<WPARAM>(warnFont_), TRUE);

    const int btnY = ScaleDpi(74, dpi);
    const int btnH = ScaleDpi(28, dpi);
    auto makeBtn = [&](const wchar_t* text, int id, int bx, int bw, bool def) {
        HWND b = CreateWindowExW(0, L"BUTTON", text,
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | (def ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),
                                 bx, btnY, bw, btnH, warnHwnd_,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst_, nullptr);
        SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(warnFont_), TRUE);
        ApplyControlDarkTheme(b, theme.dark);
    };

    makeBtn(L"Cancel",      IDC_WARN_CANCEL, pad,                   ScaleDpi(100, dpi), true);
    makeBtn(L"+10 Minutes", IDC_WARN_DELAY,  pad + ScaleDpi(110, dpi), ScaleDpi(105, dpi), false);
    makeBtn(L"Run Now",     IDC_WARN_NOW,    pad + ScaleDpi(225, dpi), ScaleDpi(105, dpi), false);

    wchar_t msg[160]{};
    wsprintfW(msg, L"Scheduled %s in %d seconds.\nApplications will NOT be force-closed.",
              PcPowerActionLabel(warnAction_), warnSecondsLeft_);
    SetWindowTextW(warnLabel_, msg);

    SetTimer(warnHwnd_, kWarnCountdownTimerId, 1000, nullptr);
    SetForegroundWindow(warnHwnd_);
}

LRESULT CALLBACK PowerManager::WarningWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    PowerManager* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<PowerManager*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<PowerManager*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            const auto theme = BuildThemePalette(IsAppsDarkMode());
            SetTextColor(hdc, theme.textPrimary);
            SetBkColor(hdc, theme.bg);
            return reinterpret_cast<LRESULT>(self->warnBgBrush_);
        }
        case WM_ERASEBKGND: {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(reinterpret_cast<HDC>(wp), &rc, self->warnBgBrush_);
            return 1;
        }
        case WM_TIMER:
            if (wp == kWarnCountdownTimerId) {
                --self->warnSecondsLeft_;
                if (self->warnSecondsLeft_ <= 0) {
                    const PcPowerAction act = self->warnAction_;
                    self->CloseWarningDialog();
                    self->PerformPcPowerExecution(act);
                    return 0;
                }
                wchar_t txt[160]{};
                wsprintfW(txt, L"Scheduled %s in %d seconds.\nApplications will NOT be force-closed.",
                          PcPowerActionLabel(self->warnAction_), self->warnSecondsLeft_);
                if (self->warnLabel_) SetWindowTextW(self->warnLabel_, txt);
                return 0;
            }
            break;
        case WM_COMMAND: {
            const int id = LOWORD(wp);
            if (id == IDC_WARN_CANCEL) {
                self->CloseWarningDialog();
                return 0;
            }
            if (id == IDC_WARN_DELAY) {
                const PcPowerAction act = self->warnAction_;
                self->CloseWarningDialog();
                self->SchedulePcActionDuration(act, 10);
                return 0;
            }
            if (id == IDC_WARN_NOW) {
                const PcPowerAction act = self->warnAction_;
                self->CloseWarningDialog();
                self->PerformPcPowerExecution(act);
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            self->CloseWarningDialog();
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace bm
