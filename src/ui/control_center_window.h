#pragma once

#include "core/types.h"
#include "monitor/monitor_worker.h"
#include "monitor/windows_display_control.h"
#include "power/power_manager.h"
#include "ui/theme.h"

#include <windows.h>
#include <functional>
#include <string>
#include <vector>

namespace bm {

struct ControlCenterCallbacks {
    std::function<void(const AppConfig&)>                        onConfigSaved;
    std::function<void(int presetIndex)>                         onApplyPreset;
    std::function<void(const MonitorProfile&)>                   onApplyProfile;
    std::function<void(const std::wstring&, uint8_t, uint32_t, bool)> onWriteVcp;
    std::function<void(const std::wstring&, bool)>               onRequestCaps;
    std::function<void(const std::wstring&)>                     onCaptureSnapshot;
    std::function<void(const std::wstring&)>                     onRestoreSnapshot;
    std::function<void()>                                        onDisplayTopologyChanged;
};

// Strictly lazy-loaded, 5-tab native Win32 Monitor Control Center.
// Window, tab controls, fonts, and dynamic VCP controls are created ONLY on Open()
// and completely destroyed on Close() to keep idle RAM minimal.
class ControlCenterWindow {
public:
    ControlCenterWindow() = default;
    ~ControlCenterWindow();

    ControlCenterWindow(const ControlCenterWindow&) = delete;
    ControlCenterWindow& operator=(const ControlCenterWindow&) = delete;

    void Open(HINSTANCE hInst, HWND ownerHost,
              const AppConfig& cfg,
              const std::vector<MonitorInfo>& monitors,
              MonitorWorker* worker,
              PowerManager* powerMgr,
              int initialTab,
              ControlCenterCallbacks callbacks);

    void Close() noexcept;
    bool IsOpen() const noexcept { return hwnd_ != nullptr; }
    HWND Handle() const noexcept { return hwnd_; }

    // Async update notifications from AppController while open
    void OnMonitorsUpdated(const std::vector<MonitorInfo>& monitors, const AppConfig& cfg);
    void OnCapabilitiesReady();
    void OnSnapshotReady();

private:
    struct DynamicVcpWidget {
        uint8_t               code = 0;
        bool                  isSlider = false;
        HWND                  label = nullptr;
        HWND                  control = nullptr;   // TRACKBAR or COMBOBOX
        HWND                  valueLabel = nullptr;
        std::vector<uint32_t> comboValues;
        uint32_t              maxVal = 100;
        int                   controlId = 0;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    void CreateBaseLayout();
    void SwitchTab(int tabIdx);
    void DestroyActiveTabControls() noexcept;
    void BuildTabRemote();
    void BuildTabDisplay();
    void BuildTabProfiles();
    void BuildTabPower();
    void BuildTabAppSettings();

    void RefreshMonitorSelector();
    void RefreshRemoteHardwareSummary();
    void PopulateDynamicVcpControls();
    void PopulateDisplayModeControls();
    void PopulateRefreshRatesForSelectedRes();
    void PopulateProfileMonitorFields();
    void UpdatePowerCountdownLabels();

    void HandleApplyDisplayModeWithRollback();
    void HandleExportDiagnosticReport();
    void HandleImportProfile();
    void HandleExportProfile();

    const MonitorInfo* SelectedMonitor() const noexcept;
    HWND AddCtrl(DWORD exStyle, const wchar_t* cls, const wchar_t* text, DWORD style,
                 int x, int y, int w, int h, int id = 0, bool bold = false, bool isCheck = false, bool isCombo = false);

    HINSTANCE              hInst_ = nullptr;
    HWND                   ownerHost_ = nullptr;
    HWND                   hwnd_ = nullptr;
    HFONT                  font_ = nullptr;
    HFONT                  fontBold_ = nullptr;
    HFONT                  fontSmall_ = nullptr;
    HBRUSH                 bgBrush_ = nullptr;
    HBRUSH                 editBrush_ = nullptr;
    UINT                   dpi_ = 96;
    ThemePalette           theme_{};

    AppConfig                cfg_;
    std::vector<MonitorInfo> monitors_;
    MonitorWorker*           worker_ = nullptr;
    PowerManager*            powerMgr_ = nullptr;
    ControlCenterCallbacks   callbacks_;

    int                      activeTab_ = 0;
    int                      selectedMonitorIdx_ = 0;
    MonitorCapabilitySet     currentCaps_;
    DisplaySettingsSnapshot  currentDisplaySnap_;

    // Persistent frame controls
    HWND tabCtrl_ = nullptr;
    HWND lblMonSel_ = nullptr;
    HWND cbMonSel_ = nullptr;

    // Active tab dynamic child HWNDs (destroyed cleanly on tab switch / close)
    std::vector<HWND>             tabCtrls_;
    std::vector<DynamicVcpWidget> vcpWidgets_;

    // Tab 0 (Virtual Remote) handles
    HWND edHwSummary_ = nullptr;
    HWND lblRemoteStatus_ = nullptr;
    HWND btnFactoryReset_ = nullptr;
    HWND btnRestoreSnap_ = nullptr;

    // Tab 1 (Display & Windows) handles
    HWND cbResolution_ = nullptr;
    HWND cbRefresh_ = nullptr;
    HWND cbOrientation_ = nullptr;
    HWND chkHdr_ = nullptr;
    HWND btnSetPrimary_ = nullptr;
    HWND lblDpiScale_ = nullptr;
    std::vector<std::pair<uint32_t, uint32_t>> uniqueRes_;

    // Tab 2 (Profiles & Limits) handles
    HWND edCustomName_ = nullptr;
    HWND edMinBr_ = nullptr;
    HWND edMaxBr_ = nullptr;
    HWND chkCtrlEnabled_ = nullptr;
    HWND chkSyncMaster_ = nullptr;
    HWND chkHideMon_ = nullptr;
    HWND edPresetNight_ = nullptr;
    HWND edPresetRead_ = nullptr;
    HWND edPresetWork_ = nullptr;
    HWND edPresetGame_ = nullptr;
    HWND edPresetDay_ = nullptr;
    HWND lbProfiles_ = nullptr;
    HWND edProfileName_ = nullptr;

    // Tab 3 (Power Manager) handles
    HWND btnMonOffSingle_ = nullptr;
    HWND edMonHours_ = nullptr;
    HWND edMonMins_ = nullptr;
    HWND edMonClkH_ = nullptr;
    HWND edMonClkM_ = nullptr;
    HWND chkMonDaily_ = nullptr;
    HWND edInactivityMins_ = nullptr;
    HWND lblMonTimerStatus_ = nullptr;
    HWND cbPcAction_ = nullptr;
    HWND edPcHours_ = nullptr;
    HWND edPcMins_ = nullptr;
    HWND edPcClkH_ = nullptr;
    HWND edPcClkM_ = nullptr;
    HWND chkPcDaily_ = nullptr;
    HWND edWarnSecs_ = nullptr;
    HWND chkWarnBefore_ = nullptr;
    HWND lblPcTimerStatus_ = nullptr;

    // Tab 4 (App, Eco Mode & Hotkeys) handles
    HWND chkEcoMode_ = nullptr;
    HWND chkFluxAuto_ = nullptr;
    HWND edFluxSetH_ = nullptr;
    HWND edFluxSetM_ = nullptr;
    HWND edFluxRiseH_ = nullptr;
    HWND edFluxRiseM_ = nullptr;
    HWND edFluxNightK_ = nullptr;
    HWND chkStartup_ = nullptr;
    HWND chkRestoreStartup_ = nullptr;
    HWND chkRestoreResume_ = nullptr;
    HWND chkSmoothFade_ = nullptr;
    HWND chkSyncOpen_ = nullptr;
    HWND chkAcrylic_ = nullptr;
    HWND chkSoftDim_ = nullptr;
    HWND chkHotkeysEn_ = nullptr;
    HWND edStep_ = nullptr;
    HWND edWheel_ = nullptr;
    HWND hkUp_ = nullptr;
    HWND hkDown_ = nullptr;
    HWND hkNight_ = nullptr;
    HWND hkWork_ = nullptr;
    HWND hkDay_ = nullptr;
    HWND hkRecover_ = nullptr;
};

} // namespace bm
