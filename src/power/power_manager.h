#pragma once

#include "core/types.h"
#include <windows.h>
#include <cstdint>
#include <functional>
#include <string>

namespace bm {

struct ScheduledTimerState {
    bool         active = false;
    bool         isClockSchedule = false;
    bool         recurringDaily = false;
    int          clockHour = 0;
    int          clockMinute = 0;
    uint64_t     fireTickMs = 0;      // Monotonic GetTickCount64 target
    std::wstring targetMonitorId;     // Empty = all monitors (for monitor timer)
    PcPowerAction pcAction = PcPowerAction::None; // For PC timer
};

// Zero-polling, event-driven Monitor & PC Power Manager using one-shot Win32 timers.
// Supports independent simultaneous Monitor and PC power timers, adaptive inactivity off,
// sleep/resume safety, and a cancellable pre-shutdown/restart warning dialog.
class PowerManager {
public:
    static constexpr UINT_PTR kTimerMonitorOffDebounce = 50;
    static constexpr UINT_PTR kTimerMonitorPower       = 51;
    static constexpr UINT_PTR kTimerPcPower            = 52;
    static constexpr UINT_PTR kTimerInactivity         = 53;

    PowerManager() = default;
    ~PowerManager();

    PowerManager(const PowerManager&) = delete;
    PowerManager& operator=(const PowerManager&) = delete;

    void Initialize(HWND hostHwnd, HINSTANCE hInst,
                    std::function<void(const std::wstring& monitorId)> onSingleMonitorOff);
    void Shutdown() noexcept;

    void SetPreferences(const PowerPreferences& prefs);
    const PowerPreferences& Preferences() const noexcept { return prefs_; }

    // Immediate actions
    void TurnOffAllMonitorsNow(uint32_t debounceMs = 250);
    bool ExecutePcActionNow(PcPowerAction action, bool bypassWarning = false);
    static bool IsHibernateSupported() noexcept;

    // Independent Monitor Power Timer
    void ScheduleMonitorOffDuration(uint32_t minutes, const std::wstring& singleMonitorId = L"");
    void ScheduleMonitorOffClock(int hour, int minute, bool recurringDaily, const std::wstring& singleMonitorId = L"");
    void CancelMonitorTimer() noexcept;

    // Independent PC Power Timer
    void SchedulePcActionDuration(PcPowerAction action, uint32_t minutes);
    void SchedulePcActionClock(PcPowerAction action, int hour, int minute, bool recurringDaily);
    void CancelPcTimer() noexcept;

    // Adaptive user inactivity auto-off (0 = disabled; zero 1s polling!)
    void SetInactivityMonitorOffMinutes(int minutes);

    // Host window message hooks
    bool HandleTimer(UINT_PTR timerId);
    void OnSuspend();
    void OnResume();

    // Read-only status queries (computed on demand when UI is open)
    const ScheduledTimerState& MonitorTimer() const noexcept { return monitorTimer_; }
    const ScheduledTimerState& PcTimer() const noexcept { return pcTimer_; }
    uint64_t MonitorRemainingSeconds() const noexcept;
    uint64_t PcRemainingSeconds() const noexcept;
    static std::wstring FormatRemaining(uint64_t seconds);

private:
    void ArmOneShotTimer(UINT_PTR timerId, uint64_t delayMs);
    void ArmInactivityTimer();
    void PerformMonitorPowerOff(const std::wstring& singleMonitorId);
    bool PerformPcPowerExecution(PcPowerAction action);
    void ShowPreActionWarningDialog(PcPowerAction action);
    void CloseWarningDialog() noexcept;

    static LRESULT CALLBACK WarningWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    HWND      hostHwnd_ = nullptr;
    HINSTANCE hInst_ = nullptr;
    std::function<void(const std::wstring&)> onSingleMonitorOff_;

    PowerPreferences    prefs_;
    ScheduledTimerState monitorTimer_;
    ScheduledTimerState pcTimer_;
    bool                inactivityMonitorsOff_ = false;

    // Lazy pre-shutdown/restart warning dialog state
    HWND          warnHwnd_ = nullptr;
    HWND          warnLabel_ = nullptr;
    HFONT         warnFont_ = nullptr;
    HBRUSH        warnBgBrush_ = nullptr;
    PcPowerAction warnAction_ = PcPowerAction::None;
    int           warnSecondsLeft_ = 0;
};

} // namespace bm
