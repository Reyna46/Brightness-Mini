#pragma once

#include "core/types.h"
#include "monitor/color_temp_engine.h"
#include "monitor/monitor_worker.h"
#include "monitor/overlay_dimmer.h"
#include "power/power_manager.h"
#include "ui/control_center_window.h"
#include "ui/hotkeys.h"
#include "ui/popup_window.h"
#include "ui/tray_icon.h"

#include <windows.h>
#include <memory>
#include <string>
#include <vector>

namespace bm {

class AppController {
public:
    AppController() = default;
    ~AppController();

    AppController(const AppController&) = delete;
    AppController& operator=(const AppController&) = delete;

    bool Initialize(HINSTANCE hInst, bool startedAtBoot);
    int  RunMessageLoop();
    void Shutdown() noexcept;

private:
    static LRESULT CALLBACK HostWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    void RegisterDeviceAndPowerNotifications();
    void UnregisterDeviceAndPowerNotifications() noexcept;

    void ShowTrayContextMenu();
    void OpenControlCenterLazy(int initialTab = 0);
    void RefreshHotkeys();
    void UpdateTrayTooltip();
    void ScheduleConfigSave();
    void FlushConfigSave();
    void ApplyUpdatedConfig(const AppConfig& updated);

    void ApplyMasterBrightness(int brightness, bool immediate);
    void ApplyMonitorBrightness(const std::wstring& monitorId, int brightness, bool immediate);
    void ApplyMonitorSoftwareDim(const std::wstring& monitorId, int softwareDim);
    void ApplyFluxSettings(bool enabled, int kelvin, bool save = true);
    void ArmFluxScheduleTimer();
    void EvaluateFluxScheduleNow();
    void StepAllMonitors(int delta);
    void ApplyPreset(int presetIndex); // 0=Night, 1=Reading, 2=Work, 3=Gaming, 4=Day
    void ApplyProfile(const MonitorProfile& profile);
    void StartSmoothPresetFade(int targetBrightness);
    void OnFadeTimerTick();
    void CancelSmoothFade() noexcept;
    void RecoverDimming();
    void OpenPopupAtTray(bool toggle);

    struct FadeTarget {
        std::wstring monitorId;
        int          startBrightness = 100;
        int          endBrightness = 100;
    };

    HINSTANCE    hInst_ = nullptr;
    HWND         hostHwnd_ = nullptr;
    UINT         wmTaskbarCreated_ = 0;

    HDEVNOTIFY            devNotify_ = nullptr;
    HPOWERNOTIFY          powerDisplayNotify_ = nullptr;
    HPOWERNOTIFY          powerMonitorNotify_ = nullptr;

    std::wstring          configPath_;
    AppConfig             cfg_;
    std::vector<MonitorInfo> monitors_;
    bool                  configDirty_ = false;
    bool                  displayAsleep_ = false;
    bool                  fadeActive_ = false;
    int                   fadeStep_ = 0;
    int                   fadeTotalSteps_ = 5;
    std::vector<FadeTarget> fadeTargets_;

    MonitorWorker         worker_;
    OverlayDimmer         overlay_;
    ColorTempEngine       colorTemp_;
    PowerManager          powerMgr_;
    TrayIcon              tray_;
    HotkeyManager         hotkeys_;
    PopupWindow           popup_;
    std::unique_ptr<ControlCenterWindow> center_; // Strictly lazy-allocated
};

} // namespace bm
