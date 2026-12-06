#include "ui/app_controller.h"
#include "core/brightness_math.h"
#include "core/config.h"
#include "core/startup.h"
#include "monitor/mccs_capabilities.h"

#include <dbt.h>
#include <powrprof.h>
#include <algorithm>
#include <cstdlib>

namespace bm {

namespace {
// GUID_DEVINTERFACE_MONITOR {E6F07B5F-EE97-4a90-B076-33F57BF4EAA7}
constexpr GUID kGuidDevInterfaceMonitor = {
    0xe6f07b5f, 0xee97, 0x4a90, { 0xb0, 0x76, 0x33, 0xf5, 0x7b, 0xf4, 0xea, 0xa7 }
};
// GUID_CONSOLE_DISPLAY_STATE {6FE69556-704A-47A0-8F24-C28D936FDA47}
constexpr GUID kGuidConsoleDisplayState = {
    0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 }
};
// GUID_MONITOR_POWER_ON {02731015-4510-4526-99E6-E5A17EBD1AEA}
constexpr GUID kGuidMonitorPowerOn = {
    0x02731015, 0x4510, 0x4526, { 0x99, 0xe6, 0xe5, 0xa1, 0x7e, 0xbd, 0x1a, 0xea }
};

constexpr UINT_PTR kConfigSaveTimerId = 42;
constexpr UINT_PTR kSmoothFadeTimerId = 43;
constexpr UINT_PTR kFluxScheduleTimerId = 44;

constexpr UINT IDM_OPEN_POPUP      = 2001;
constexpr UINT IDM_OPEN_CENTER     = 2002;
constexpr UINT IDM_PRESET_NIGHT    = 2010;
constexpr UINT IDM_PRESET_READ     = 2011;
constexpr UINT IDM_PRESET_WORK     = 2012;
constexpr UINT IDM_PRESET_GAME     = 2013;
constexpr UINT IDM_PRESET_DAY      = 2014;
constexpr UINT IDM_FLUX_OFF        = 2015;
constexpr UINT IDM_FLUX_4500       = 2016;
constexpr UINT IDM_FLUX_3400       = 2017;
constexpr UINT IDM_FLUX_2700       = 2018;
constexpr UINT IDM_FLUX_1900       = 2019;
constexpr UINT IDM_FLUX_AUTO       = 2029;
constexpr UINT IDM_PWR_MON_NOW     = 2020;
constexpr UINT IDM_PWR_MON_10      = 2021;
constexpr UINT IDM_PWR_MON_30      = 2022;
constexpr UINT IDM_PWR_PC_SD_60    = 2023;
constexpr UINT IDM_PWR_PC_SD_120   = 2024;
constexpr UINT IDM_PWR_CANCEL_ALL  = 2025;
constexpr UINT IDM_PWR_OPEN_TAB    = 2026;
constexpr UINT IDM_ECO_MODE        = 2030;
constexpr UINT IDM_REFRESH         = 2031;
constexpr UINT IDM_RECOVER_DIM     = 2032;
constexpr UINT IDM_STARTUP         = 2033;
constexpr UINT IDM_EXIT            = 2039;
} // namespace

AppController::~AppController() {
    Shutdown();
}

bool AppController::Initialize(HINSTANCE hInst, bool /*startedAtBoot*/) {
    hInst_ = hInst;
    wmTaskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");

    configPath_ = ResolveConfigPath();
    LoadConfig(configPath_, cfg_);
    cfg_.runAtStartup = IsRunAtStartupEnabled();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = HostWndProc;
    wc.hInstance = hInst_;
    wc.lpszClassName = kHostWindowClass;
    RegisterClassExW(&wc);

    hostHwnd_ = CreateWindowExW(
        0, kHostWindowClass, L"Brightness Mini Host",
        WS_OVERLAPPED, 0, 0, 0, 0,
        nullptr, nullptr, hInst_, this);
    if (!hostHwnd_) {
        return false;
    }

    overlay_.Initialize(hInst_);
    powerMgr_.Initialize(hostHwnd_, hInst_, [this](const std::wstring& monId) {
        worker_.RequestSetVcpFeature(monId, vcp::kPowerMode, 0x04, true);
    });
    powerMgr_.SetPreferences(cfg_.power);

    PopupCallbacks cbs;
    cbs.onMasterChanged = [this](int val) { ApplyMasterBrightness(val, false); };
    cbs.onMonitorBrightnessChanged = [this](const std::wstring& id, int val) { ApplyMonitorBrightness(id, val, false); };
    cbs.onMonitorSoftwareDimChanged = [this](const std::wstring& id, int dim) { ApplyMonitorSoftwareDim(id, dim); };
    cbs.onFluxChanged = [this](bool en, int kelvin) {
        cfg_.flux.autoSchedule = false; // Manual slider drag overrides auto until re-enabled
        if (hostHwnd_) KillTimer(hostHwnd_, kFluxScheduleTimerId);
        ApplyFluxSettings(en, kelvin, true);
    };
    cbs.onFluxAutoToggled = [this](bool autoSched) {
        cfg_.flux.autoSchedule = autoSched;
        EvaluateFluxScheduleNow();
        ArmFluxScheduleTimer();
        ScheduleConfigSave();
        popup_.UpdateData(monitors_, cfg_);
    };
    cbs.onPresetSelected = [this](int idx) { ApplyPreset(idx); };
    cbs.onRefreshRequested = [this]() { worker_.RequestRefresh(false, 0); };
    cbs.onControlCenterRequested = [this](int tab) { OpenControlCenterLazy(tab); };
    cbs.onStartupToggled = [this](bool en) {
        if (SetRunAtStartup(en)) cfg_.runAtStartup = en;
        else cfg_.runAtStartup = IsRunAtStartupEnabled();
        popup_.UpdateData(monitors_, cfg_);
    };
    cbs.onSoftwareDimToggled = [this](bool en) {
        cfg_.enableSoftwareDimming = en;
        if (!en) {
            for (auto& m : monitors_) m.softwareDim = 0;
        }
        overlay_.Apply(monitors_, cfg_.enableSoftwareDimming);
        RefreshHotkeys();
        ScheduleConfigSave();
        popup_.UpdateData(monitors_, cfg_);
    };
    cbs.onTurnOffMonitors = [this]() { powerMgr_.TurnOffAllMonitorsNow(300); };
    cbs.onRecoverDimming = [this]() { RecoverDimming(); };
    popup_.Initialize(hInst_, std::move(cbs));

    tray_.Create(hostHwnd_, hInst_, WM_APP_TRAY_CALLBACK);
    RegisterDeviceAndPowerNotifications();
    RefreshHotkeys();

    worker_.SetSavedStates(cfg_.monitors);
    worker_.Start(hostHwnd_, ResolveCapsCachePath(configPath_));
    worker_.RequestRefresh(cfg_.restoreOnStartup, 0);
    ArmFluxScheduleTimer();

    return true;
}

int AppController::RunMessageLoop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (center_ && center_->IsOpen() && IsDialogMessageW(center_->Handle(), &msg)) {
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

void AppController::Shutdown() noexcept {
    CancelSmoothFade();
    if (hostHwnd_) KillTimer(hostHwnd_, kFluxScheduleTimerId);
    colorTemp_.RestoreAll();
    powerMgr_.Shutdown();
    FlushConfigSave();
    if (center_) {
        center_->Close();
        center_.reset();
    }
    popup_.Destroy();
    overlay_.DestroyAll();
    hotkeys_.UnregisterAll();
    tray_.Destroy();
    UnregisterDeviceAndPowerNotifications();
    worker_.Stop();
    if (hostHwnd_) {
        DestroyWindow(hostHwnd_);
        hostHwnd_ = nullptr;
    }
}

void AppController::RegisterDeviceAndPowerNotifications() {
    DEV_BROADCAST_DEVICEINTERFACE_W dbi{};
    dbi.dbcc_size = sizeof(dbi);
    dbi.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    dbi.dbcc_classguid = kGuidDevInterfaceMonitor;
    devNotify_ = RegisterDeviceNotificationW(hostHwnd_, &dbi, DEVICE_NOTIFY_WINDOW_HANDLE);

    powerDisplayNotify_ = RegisterPowerSettingNotification(hostHwnd_, &kGuidConsoleDisplayState, DEVICE_NOTIFY_WINDOW_HANDLE);
    powerMonitorNotify_ = RegisterPowerSettingNotification(hostHwnd_, &kGuidMonitorPowerOn, DEVICE_NOTIFY_WINDOW_HANDLE);
}

void AppController::UnregisterDeviceAndPowerNotifications() noexcept {
    if (devNotify_)          { UnregisterDeviceNotification(devNotify_); devNotify_ = nullptr; }
    if (powerDisplayNotify_) { UnregisterPowerSettingNotification(powerDisplayNotify_); powerDisplayNotify_ = nullptr; }
    if (powerMonitorNotify_) { UnregisterPowerSettingNotification(powerMonitorNotify_); powerMonitorNotify_ = nullptr; }
}

void AppController::RefreshHotkeys() {
    const bool forceRecovery = cfg_.enableSoftwareDimming || overlay_.HasActiveOverlays();
    hotkeys_.ApplyConfig(hostHwnd_, cfg_, forceRecovery);
}

void AppController::UpdateTrayTooltip() {
    std::vector<int> vals;
    vals.reserve(monitors_.size());
    for (const auto& m : monitors_) {
        if (!m.hidden) vals.push_back(m.brightness);
    }
    if (vals.empty()) {
        tray_.SetTooltip(L"Brightness Mini");
        return;
    }
    const int avg = ComputeMasterBrightness(vals);

    wchar_t tip[128]{};
    if (vals.size() == 1) {
        wsprintfW(tip, L"Brightness Mini — %d%%%s", avg, cfg_.ecoMode ? L" [Eco]" : L"");
    } else {
        wsprintfW(tip, L"Brightness Mini — %d%% (%u displays)%s",
                  avg, static_cast<unsigned>(vals.size()), cfg_.ecoMode ? L" [Eco]" : L"");
    }
    tray_.SetTooltip(tip);
}

void AppController::ScheduleConfigSave() {
    configDirty_ = true;
    if (hostHwnd_) {
        SetTimer(hostHwnd_, kConfigSaveTimerId, 500, nullptr);
    }
}

void AppController::FlushConfigSave() {
    if (hostHwnd_) {
        KillTimer(hostHwnd_, kConfigSaveTimerId);
    }
    if (!configDirty_) return;
    configDirty_ = false;
    for (const auto& m : monitors_) {
        cfg_.SetMonitorState(m.id, m.brightness, m.softwareDim);
    }
    worker_.SetSavedStates(cfg_.monitors);
    SaveConfig(configPath_, cfg_);
}

void AppController::ApplyUpdatedConfig(const AppConfig& updated) {
    const bool prevStartup = cfg_.runAtStartup;
    cfg_ = updated;
    if (cfg_.runAtStartup != prevStartup) {
        if (!SetRunAtStartup(cfg_.runAtStartup)) {
            cfg_.runAtStartup = IsRunAtStartupEnabled();
        }
    }
    for (auto& m : monitors_) {
        if (const auto* st = cfg_.FindMonitorState(m.id)) {
            m.hidden = st->hidden;
            m.customName = st->customName;
            m.minBrightness = ClampBrightness(st->minBrightness);
            m.maxBrightness = std::max(m.minBrightness, ClampBrightness(st->maxBrightness));
            m.controlEnabled = st->controlEnabled;
            m.syncSelected = st->syncSelected;
        }
        if (!cfg_.enableSoftwareDimming) {
            m.softwareDim = 0;
        }
    }
    powerMgr_.SetPreferences(cfg_.power);
    overlay_.Apply(monitors_, cfg_.enableSoftwareDimming);
    if (cfg_.flux.autoSchedule) {
        EvaluateFluxScheduleNow();
    } else {
        colorTemp_.Apply(monitors_, cfg_.flux.enabled, cfg_.flux.kelvin);
    }
    ArmFluxScheduleTimer();
    RefreshHotkeys();
    UpdateTrayTooltip();
    configDirty_ = true;
    FlushConfigSave();
    popup_.UpdateData(monitors_, cfg_);
    if (center_ && center_->IsOpen()) {
        center_->OnMonitorsUpdated(monitors_, cfg_);
    }
}

void AppController::CancelSmoothFade() noexcept {
    if (fadeActive_ && hostHwnd_) {
        KillTimer(hostHwnd_, kSmoothFadeTimerId);
    }
    fadeActive_ = false;
    fadeStep_ = 0;
    fadeTargets_.clear();
}

void AppController::StartSmoothPresetFade(int targetBrightness) {
    CancelSmoothFade();
    const int clamped = ClampBrightness(targetBrightness);

    fadeTargets_.clear();
    int maxDelta = 0;
    for (const auto& m : monitors_) {
        if (m.hidden || !m.controlEnabled || !m.syncSelected) continue;
        const int target = ApplyBrightnessLimits(clamped, m.minBrightness, m.maxBrightness);
        const int d = std::abs(target - m.brightness);
        if (d > 0) {
            fadeTargets_.push_back(FadeTarget{ m.id, m.brightness, target });
            if (d > maxDelta) maxDelta = d;
        }
    }

    // Eco Mode bypasses fade animations for zero extra timer wakeups
    if (fadeTargets_.empty() || maxDelta <= 4 || !cfg_.smoothTransitions || cfg_.ecoMode) {
        ApplyMasterBrightness(clamped, true);
        return;
    }

    fadeTotalSteps_ = std::clamp(maxDelta / 12 + 2, 4, 6);
    fadeStep_ = 0;
    fadeActive_ = true;
    OnFadeTimerTick();
    if (fadeActive_ && hostHwnd_) {
        SetTimer(hostHwnd_, kSmoothFadeTimerId, 45, nullptr);
    }
}

void AppController::OnFadeTimerTick() {
    if (!fadeActive_) return;
    ++fadeStep_;
    const bool isLast = (fadeStep_ >= fadeTotalSteps_);

    const float t = isLast ? 1.0f : (static_cast<float>(fadeStep_) / static_cast<float>(fadeTotalSteps_));
    const float eased = 1.0f - (1.0f - t) * (1.0f - t);

    for (const auto& ft : fadeTargets_) {
        const int val = isLast
            ? ft.endBrightness
            : ClampBrightness(ft.startBrightness +
                              static_cast<int>((ft.endBrightness - ft.startBrightness) * eased + (ft.endBrightness >= ft.startBrightness ? 0.5f : -0.5f)));
        for (auto& m : monitors_) {
            if (m.id == ft.monitorId) {
                m.brightness = val;
                cfg_.SetMonitorState(m.id, m.brightness, m.softwareDim);
                if (m.hardwareSupported) {
                    worker_.RequestSetBrightness(m.id, val, true);
                }
                break;
            }
        }
    }

    overlay_.Apply(monitors_, cfg_.enableSoftwareDimming);
    UpdateTrayTooltip();
    popup_.UpdateData(monitors_, cfg_);

    if (isLast) {
        CancelSmoothFade();
        ScheduleConfigSave();
    }
}

void AppController::OpenPopupAtTray(bool toggle) {
    tray_.DisarmWheelHook();
    RECT rc{};
    const bool hasRc = tray_.GetIconRect(rc);
    if (toggle) {
        popup_.Toggle(hasRc ? &rc : nullptr, monitors_, cfg_);
    } else {
        popup_.Show(hasRc ? &rc : nullptr, monitors_, cfg_);
    }
    // Eco Mode skips automatic background sync on popup open unless manually refreshed
    if (popup_.IsVisible() && cfg_.syncOnPopupOpen && !cfg_.ecoMode) {
        worker_.RequestSyncHardwareBrightness();
    }
}

void AppController::ApplyMasterBrightness(int brightness, bool immediate) {
    CancelSmoothFade();
    const int clamped = ClampBrightness(brightness);
    for (auto& m : monitors_) {
        if (m.hidden || !m.controlEnabled || !m.syncSelected) continue;
        const int limited = ApplyBrightnessLimits(clamped, m.minBrightness, m.maxBrightness);
        m.brightness = limited;
        cfg_.SetMonitorState(m.id, m.brightness, m.softwareDim);
        if (m.hardwareSupported) {
            worker_.RequestSetBrightness(m.id, limited, immediate);
        }
    }
    overlay_.Apply(monitors_, cfg_.enableSoftwareDimming);
    UpdateTrayTooltip();
    ScheduleConfigSave();
    popup_.UpdateData(monitors_, cfg_);
}

void AppController::ApplyMonitorBrightness(const std::wstring& monitorId, int brightness, bool immediate) {
    CancelSmoothFade();
    for (auto& m : monitors_) {
        if (m.id == monitorId) {
            if (!m.controlEnabled) return;
            const int limited = ApplyBrightnessLimits(brightness, m.minBrightness, m.maxBrightness);
            m.brightness = limited;
            cfg_.SetMonitorState(m.id, m.brightness, m.softwareDim);
            if (m.hardwareSupported) {
                worker_.RequestSetBrightness(m.id, limited, immediate);
            }
            break;
        }
    }
    overlay_.Apply(monitors_, cfg_.enableSoftwareDimming);
    UpdateTrayTooltip();
    ScheduleConfigSave();
    popup_.UpdateData(monitors_, cfg_);
}

void AppController::ApplyMonitorSoftwareDim(const std::wstring& monitorId, int softwareDim) {
    const int clamped = ClampSoftwareDim(softwareDim);
    for (auto& m : monitors_) {
        if (m.id == monitorId) {
            if (!m.controlEnabled) return;
            m.softwareDim = clamped;
            cfg_.SetMonitorState(m.id, m.brightness, m.softwareDim);
            break;
        }
    }
    overlay_.Apply(monitors_, cfg_.enableSoftwareDimming);
    RefreshHotkeys();
    ScheduleConfigSave();
    popup_.UpdateData(monitors_, cfg_);
}

void AppController::StepAllMonitors(int delta) {
    CancelSmoothFade();
    if (monitors_.empty()) return;

    for (auto& m : monitors_) {
        if (m.hidden || !m.controlEnabled || !m.syncSelected) continue;
        if (cfg_.enableSoftwareDimming && m.hardwareSupported) {
            if (delta < 0) {
                if (m.brightness > m.minBrightness) {
                    const int next = m.brightness + delta;
                    if (next >= m.minBrightness) {
                        m.brightness = next;
                    } else {
                        m.brightness = m.minBrightness;
                        m.softwareDim = ClampSoftwareDim(m.softwareDim + (m.minBrightness - next));
                    }
                } else {
                    m.softwareDim = ClampSoftwareDim(m.softwareDim + (-delta));
                }
            } else if (delta > 0) {
                if (m.softwareDim > 0) {
                    const int nextDim = m.softwareDim - delta;
                    if (nextDim >= 0) {
                        m.softwareDim = nextDim;
                    } else {
                        m.softwareDim = 0;
                        m.brightness = ApplyBrightnessLimits(m.brightness + (-nextDim), m.minBrightness, m.maxBrightness);
                    }
                } else {
                    m.brightness = ApplyBrightnessLimits(m.brightness + delta, m.minBrightness, m.maxBrightness);
                }
            }
        } else {
            m.brightness = ApplyBrightnessLimits(m.brightness + delta, m.minBrightness, m.maxBrightness);
        }

        cfg_.SetMonitorState(m.id, m.brightness, m.softwareDim);
        if (m.hardwareSupported) {
            worker_.RequestSetBrightness(m.id, m.brightness, false);
        }
    }

    overlay_.Apply(monitors_, cfg_.enableSoftwareDimming);
    RefreshHotkeys();
    UpdateTrayTooltip();
    ScheduleConfigSave();
    popup_.UpdateData(monitors_, cfg_);
}

void AppController::ApplyPreset(int presetIndex) {
    int target = cfg_.presets.work;
    switch (presetIndex) {
        case 0: target = cfg_.presets.night;   break;
        case 1: target = cfg_.presets.reading; break;
        case 2: target = cfg_.presets.work;    break;
        case 3: target = cfg_.presets.gaming;  break;
        case 4: target = cfg_.presets.day;     break;
        default: break;
    }

    if (presetIndex >= 2) {
        for (auto& m : monitors_) {
            if (!m.hidden && m.controlEnabled && m.syncSelected) m.softwareDim = 0;
        }
    }
    StartSmoothPresetFade(target);
}

void AppController::ApplyProfile(const MonitorProfile& profile) {
    CancelSmoothFade();
    for (const auto& e : profile.entries) {
        for (auto& m : monitors_) {
            if (m.id == e.monitorId && m.controlEnabled) {
                const int br = ApplyBrightnessLimits(e.brightness, m.minBrightness, m.maxBrightness);
                m.brightness = br;
                m.softwareDim = ClampSoftwareDim(e.softwareDim);
                cfg_.SetMonitorState(m.id, m.brightness, m.softwareDim);
                if (m.hardwareSupported) {
                    worker_.RequestSetBrightness(m.id, br, true);
                    if (e.hasContrast)  worker_.RequestSetVcpFeature(m.id, vcp::kContrast, e.contrast, true);
                    if (e.hasSharpness) worker_.RequestSetVcpFeature(m.id, vcp::kSharpness, e.sharpness, true);
                    if (e.hasColorTemp) worker_.RequestSetVcpFeature(m.id, vcp::kColorTempPreset, e.colorTemp, true);
                    if (e.hasVolume)    worker_.RequestSetVcpFeature(m.id, vcp::kSpeakerVolume, e.volume, true);
                }
                break;
            }
        }
    }
    overlay_.Apply(monitors_, cfg_.enableSoftwareDimming);
    UpdateTrayTooltip();
    ScheduleConfigSave();
    popup_.UpdateData(monitors_, cfg_);
}

void AppController::ApplyFluxSettings(bool enabled, int kelvin, bool save) {
    cfg_.flux.enabled = enabled && (kelvin < kKelvinDaylight);
    cfg_.flux.kelvin = ClampKelvin(kelvin);
    colorTemp_.Apply(monitors_, cfg_.flux.enabled, cfg_.flux.kelvin);
    RefreshHotkeys();
    if (save) ScheduleConfigSave();
    popup_.UpdateData(monitors_, cfg_);
}

void AppController::EvaluateFluxScheduleNow() {
    if (!cfg_.flux.autoSchedule) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    const bool isNight = IsInNightSchedule(
        st.wHour, st.wMinute,
        cfg_.flux.sunsetHour, cfg_.flux.sunsetMinute,
        cfg_.flux.sunriseHour, cfg_.flux.sunriseMinute);
    if (isNight) {
        ApplyFluxSettings(true, cfg_.flux.nightKelvin, false);
    } else {
        ApplyFluxSettings(false, kKelvinDaylight, false);
    }
}

void AppController::ArmFluxScheduleTimer() {
    if (!hostHwnd_) return;
    KillTimer(hostHwnd_, kFluxScheduleTimerId);
    if (!cfg_.flux.autoSchedule) return;

    SYSTEMTIME st{};
    GetLocalTime(&st);
    const uint64_t msToSunset  = ComputeMsUntilClockTime(st.wHour, st.wMinute, st.wSecond, cfg_.flux.sunsetHour, cfg_.flux.sunsetMinute);
    const uint64_t msToSunrise = ComputeMsUntilClockTime(st.wHour, st.wMinute, st.wSecond, cfg_.flux.sunriseHour, cfg_.flux.sunriseMinute);
    const uint64_t nextMs = std::min(msToSunset, msToSunrise);
    // Single exact one-shot Win32 timer (capped at 12h hop, zero polling!)
    const uint64_t clamped = std::clamp<uint64_t>(nextMs, 1000ULL, 12ULL * 3600ULL * 1000ULL);
    SetTimer(hostHwnd_, kFluxScheduleTimerId, static_cast<UINT>(clamped), nullptr);
}

void AppController::RecoverDimming() {
    CancelSmoothFade();
    overlay_.DestroyAll();
    colorTemp_.RestoreAll();
    cfg_.flux.enabled = false;
    cfg_.flux.kelvin = kKelvinDaylight;
    cfg_.flux.autoSchedule = false;
    if (hostHwnd_) KillTimer(hostHwnd_, kFluxScheduleTimerId);
    for (auto& m : monitors_) {
        m.softwareDim = 0;
        if (m.brightness < 50) {
            m.brightness = 50;
            if (m.hardwareSupported) {
                worker_.RequestSetBrightness(m.id, 50, true);
            }
        }
        cfg_.SetMonitorState(m.id, m.brightness, 0);
    }
    overlay_.Apply(monitors_, cfg_.enableSoftwareDimming);
    RefreshHotkeys();
    UpdateTrayTooltip();
    ScheduleConfigSave();
    popup_.UpdateData(monitors_, cfg_);
}

void AppController::OpenControlCenterLazy(int initialTab) {
    if (!center_) {
        center_ = std::make_unique<ControlCenterWindow>();
    }
    cfg_.runAtStartup = IsRunAtStartupEnabled();

    ControlCenterCallbacks cbs;
    cbs.onConfigSaved = [this](const AppConfig& updated) { ApplyUpdatedConfig(updated); };
    cbs.onApplyPreset = [this](int idx) { ApplyPreset(idx); };
    cbs.onApplyProfile = [this](const MonitorProfile& p) { ApplyProfile(p); };
    cbs.onWriteVcp = [this](const std::wstring& monId, uint8_t code, uint32_t val, bool imm) {
        if (code == vcp::kBrightness) {
            ApplyMonitorBrightness(monId, static_cast<int>(val), imm);
        } else {
            worker_.RequestSetVcpFeature(monId, code, val, imm);
        }
    };
    cbs.onRequestCaps = [this](const std::wstring& monId, bool force) {
        worker_.RequestDiscoverCapabilities(monId, force);
    };
    cbs.onCaptureSnapshot = [this](const std::wstring& monId) {
        worker_.RequestCaptureSnapshot(monId);
    };
    cbs.onRestoreSnapshot = [this](const std::wstring& monId) {
        worker_.RequestRestoreSnapshot(monId);
    };
    cbs.onDisplayTopologyChanged = [this]() {
        worker_.RequestRefresh(false, 400);
    };

    center_->Open(hInst_, hostHwnd_, cfg_, monitors_, &worker_, &powerMgr_, initialTab, std::move(cbs));
}

void AppController::ShowTrayContextMenu() {
    tray_.DisarmWheelHook();
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    HMENU presetSub = CreatePopupMenu();
    wchar_t lbl[64]{};
    wsprintfW(lbl, L"Night (%d%%)",   cfg_.presets.night);   AppendMenuW(presetSub, MF_STRING, IDM_PRESET_NIGHT, lbl);
    wsprintfW(lbl, L"Reading (%d%%)", cfg_.presets.reading); AppendMenuW(presetSub, MF_STRING, IDM_PRESET_READ,  lbl);
    wsprintfW(lbl, L"Work (%d%%)",    cfg_.presets.work);    AppendMenuW(presetSub, MF_STRING, IDM_PRESET_WORK,  lbl);
    wsprintfW(lbl, L"Gaming (%d%%)",  cfg_.presets.gaming);  AppendMenuW(presetSub, MF_STRING, IDM_PRESET_GAME,  lbl);
    wsprintfW(lbl, L"Day (%d%%)",     cfg_.presets.day);     AppendMenuW(presetSub, MF_STRING, IDM_PRESET_DAY,   lbl);

    HMENU powerSub = CreatePopupMenu();
    AppendMenuW(powerSub, MF_STRING, IDM_PWR_MON_NOW,   L"Turn Off All Monitors Now");
    AppendMenuW(powerSub, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(powerSub, MF_STRING, IDM_PWR_MON_10,    L"Monitors Off in 10 Minutes");
    AppendMenuW(powerSub, MF_STRING, IDM_PWR_MON_30,    L"Monitors Off in 30 Minutes");
    AppendMenuW(powerSub, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(powerSub, MF_STRING, IDM_PWR_PC_SD_60,  L"PC Shutdown in 1 Hour");
    AppendMenuW(powerSub, MF_STRING, IDM_PWR_PC_SD_120, L"PC Shutdown in 2 Hours");
    if (powerMgr_.MonitorTimer().active || powerMgr_.PcTimer().active) {
        AppendMenuW(powerSub, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(powerSub, MF_STRING, IDM_PWR_CANCEL_ALL, L"Cancel All Active Power Timers");
    }
    AppendMenuW(powerSub, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(powerSub, MF_STRING, IDM_PWR_OPEN_TAB,  L"Open Power Manager...");

    HMENU fluxSub = CreatePopupMenu();
    AppendMenuW(fluxSub, MF_STRING | (!cfg_.flux.enabled ? MF_CHECKED : 0), IDM_FLUX_OFF,  L"Off — Daylight (6500K)");
    AppendMenuW(fluxSub, MF_STRING | (cfg_.flux.enabled && cfg_.flux.kelvin == 4500 ? MF_CHECKED : 0), IDM_FLUX_4500, L"Reading (4500K)");
    AppendMenuW(fluxSub, MF_STRING | (cfg_.flux.enabled && cfg_.flux.kelvin == 3400 ? MF_CHECKED : 0), IDM_FLUX_3400, L"Halogen / Evening (3400K)");
    AppendMenuW(fluxSub, MF_STRING | (cfg_.flux.enabled && cfg_.flux.kelvin == 2700 ? MF_CHECKED : 0), IDM_FLUX_2700, L"Warm Incandescent (2700K)");
    AppendMenuW(fluxSub, MF_STRING | (cfg_.flux.enabled && cfg_.flux.kelvin == 1900 ? MF_CHECKED : 0), IDM_FLUX_1900, L"Candlelight (1900K)");
    AppendMenuW(fluxSub, MF_SEPARATOR, 0, nullptr);
    wchar_t autoFluxLbl[80]{};
    wsprintfW(autoFluxLbl, L"Auto Sunset → Sunrise (%02d:%02d–%02d:%02d)",
              cfg_.flux.sunsetHour, cfg_.flux.sunsetMinute, cfg_.flux.sunriseHour, cfg_.flux.sunriseMinute);
    AppendMenuW(fluxSub, MF_STRING | (cfg_.flux.autoSchedule ? MF_CHECKED : 0), IDM_FLUX_AUTO, autoFluxLbl);

    AppendMenuW(menu, MF_STRING, IDM_OPEN_POPUP,  L"Open Brightness Controls");
    AppendMenuW(menu, MF_STRING, IDM_OPEN_CENTER, L"Monitor Control Center...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(presetSub), L"Presets");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(fluxSub),   L"Warmth (f.lux)");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(powerSub),  L"Power Manager");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (cfg_.ecoMode ? MF_CHECKED : 0), IDM_ECO_MODE, L"Eco Mode (Ultra Low Resource)");
    AppendMenuW(menu, MF_STRING, IDM_REFRESH, L"Refresh Monitors");
    if (overlay_.HasActiveOverlays() || cfg_.enableSoftwareDimming) {
        AppendMenuW(menu, MF_STRING, IDM_RECOVER_DIM, L"Reset / Recover Dimming");
    }
    AppendMenuW(menu, MF_STRING | (IsRunAtStartupEnabled() ? MF_CHECKED : 0),
                IDM_STARTUP, L"Run at Windows Startup");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"Exit");

    SetMenuDefaultItem(menu, IDM_OPEN_POPUP, FALSE);

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hostHwnd_);
    const UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                                    pt.x, pt.y, 0, hostHwnd_, nullptr);
    PostMessageW(hostHwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);

    switch (cmd) {
        case IDM_OPEN_POPUP:    OpenPopupAtTray(false); break;
        case IDM_OPEN_CENTER:   OpenControlCenterLazy(0); break;
        case IDM_PRESET_NIGHT:  ApplyPreset(0); break;
        case IDM_PRESET_READ:   ApplyPreset(1); break;
        case IDM_PRESET_WORK:   ApplyPreset(2); break;
        case IDM_PRESET_GAME:   ApplyPreset(3); break;
        case IDM_PRESET_DAY:    ApplyPreset(4); break;
        case IDM_FLUX_OFF:      cfg_.flux.autoSchedule = false; KillTimer(hostHwnd_, kFluxScheduleTimerId); ApplyFluxSettings(false, 6500); break;
        case IDM_FLUX_4500:     cfg_.flux.autoSchedule = false; KillTimer(hostHwnd_, kFluxScheduleTimerId); ApplyFluxSettings(true, 4500); break;
        case IDM_FLUX_3400:     cfg_.flux.autoSchedule = false; KillTimer(hostHwnd_, kFluxScheduleTimerId); ApplyFluxSettings(true, 3400); break;
        case IDM_FLUX_2700:     cfg_.flux.autoSchedule = false; KillTimer(hostHwnd_, kFluxScheduleTimerId); ApplyFluxSettings(true, 2700); break;
        case IDM_FLUX_1900:     cfg_.flux.autoSchedule = false; KillTimer(hostHwnd_, kFluxScheduleTimerId); ApplyFluxSettings(true, 1900); break;
        case IDM_FLUX_AUTO:
            cfg_.flux.autoSchedule = !cfg_.flux.autoSchedule;
            EvaluateFluxScheduleNow();
            ArmFluxScheduleTimer();
            ScheduleConfigSave();
            popup_.UpdateData(monitors_, cfg_);
            break;
        case IDM_PWR_MON_NOW:   powerMgr_.TurnOffAllMonitorsNow(300); break;
        case IDM_PWR_MON_10:    powerMgr_.ScheduleMonitorOffDuration(10); break;
        case IDM_PWR_MON_30:    powerMgr_.ScheduleMonitorOffDuration(30); break;
        case IDM_PWR_PC_SD_60:  powerMgr_.SchedulePcActionDuration(PcPowerAction::Shutdown, 60); break;
        case IDM_PWR_PC_SD_120: powerMgr_.SchedulePcActionDuration(PcPowerAction::Shutdown, 120); break;
        case IDM_PWR_CANCEL_ALL:
            powerMgr_.CancelMonitorTimer();
            powerMgr_.CancelPcTimer();
            break;
        case IDM_PWR_OPEN_TAB:  OpenControlCenterLazy(3); break;
        case IDM_ECO_MODE:
            cfg_.ecoMode = !cfg_.ecoMode;
            ScheduleConfigSave();
            UpdateTrayTooltip();
            popup_.UpdateData(monitors_, cfg_);
            if (cfg_.ecoMode) {
                CancelSmoothFade();
                SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
            }
            break;
        case IDM_REFRESH:       worker_.RequestRefresh(false, 0); break;
        case IDM_RECOVER_DIM:   RecoverDimming(); break;
        case IDM_STARTUP: {
            const bool next = !IsRunAtStartupEnabled();
            SetRunAtStartup(next);
            cfg_.runAtStartup = IsRunAtStartupEnabled();
            popup_.UpdateData(monitors_, cfg_);
            break;
        }
        case IDM_EXIT:          PostQuitMessage(0); break;
        default:                break;
    }
}

LRESULT CALLBACK AppController::HostWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    AppController* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<AppController*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hostHwnd_ = hwnd;
    } else {
        self = reinterpret_cast<AppController*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->HandleMessage(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT AppController::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    if (wmTaskbarCreated_ != 0 && msg == wmTaskbarCreated_) {
        tray_.RecreateAfterTaskbarRestart();
        UpdateTrayTooltip();
        return 0;
    }

    switch (msg) {
        case WM_APP_TRAY_CALLBACK: {
            const UINT ev = LOWORD(lp);
            switch (ev) {
                case WM_MOUSEMOVE:
                    tray_.OnTrayMouseMove();
                    break;
                case NIN_SELECT:
                case NIN_KEYSELECT:
                    OpenPopupAtTray(true);
                    break;
                case WM_CONTEXTMENU:
                    ShowTrayContextMenu();
                    break;
                default:
                    break;
            }
            return 0;
        }

        case WM_APP_TRAY_WHEEL: {
            const short delta = static_cast<short>(wp);
            const int step = (delta > 0) ? cfg_.wheelStep : -cfg_.wheelStep;
            StepAllMonitors(step);
            return 0;
        }

        case WM_APP_SHOW_POPUP:
            OpenPopupAtTray(false);
            return 0;

        case WM_APP_MONITORS_UPDATED: {
            monitors_ = worker_.GetMonitorsSnapshot();
            overlay_.Apply(monitors_, cfg_.enableSoftwareDimming);
            if (cfg_.flux.autoSchedule) {
                EvaluateFluxScheduleNow();
            } else if (cfg_.flux.enabled) {
                colorTemp_.Apply(monitors_, true, cfg_.flux.kelvin);
            }
            RefreshHotkeys();
            UpdateTrayTooltip();
            popup_.UpdateData(monitors_, cfg_);
            if (center_ && center_->IsOpen()) {
                center_->OnMonitorsUpdated(monitors_, cfg_);
            } else if (!popup_.IsVisible()) {
                SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
            }
            return 0;
        }

        case WM_APP_BRIGHTNESS_APPLIED: {
            auto snap = worker_.GetMonitorsSnapshot();
            for (auto& m : monitors_) {
                for (const auto& s : snap) {
                    if (m.id == s.id) {
                        m.hasError = s.hasError;
                        m.method = s.method;
                        break;
                    }
                }
            }
            popup_.UpdateData(monitors_, cfg_);
            return 0;
        }

        case WM_APP_CAPS_READY:
            if (center_ && center_->IsOpen()) {
                center_->OnCapabilitiesReady();
            }
            return 0;

        case WM_APP_SNAPSHOT_READY:
            if (center_ && center_->IsOpen()) {
                center_->OnSnapshotReady();
            }
            return 0;

        case WM_APP_VCP_APPLIED:
            return 0;

        case WM_APP_SETTINGS_CLOSED:
            center_.reset();
            SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
            return 0;

        case WM_HOTKEY: {
            const auto id = static_cast<HotkeyId>(wp);
            switch (id) {
                case HotkeyId::BrightnessUp:   StepAllMonitors(+cfg_.stepSize); break;
                case HotkeyId::BrightnessDown: StepAllMonitors(-cfg_.stepSize); break;
                case HotkeyId::PresetNight:    ApplyPreset(0); break;
                case HotkeyId::PresetWork:     ApplyPreset(2); break;
                case HotkeyId::PresetDay:      ApplyPreset(4); break;
                case HotkeyId::RecoverDimming: RecoverDimming(); break;
                default: break;
            }
            return 0;
        }

        case WM_TIMER:
            if (powerMgr_.HandleTimer(wp)) return 0;
            if (wp == TrayIcon::kHoverTimerId) {
                tray_.OnHoverTimerTick();
                return 0;
            }
            if (wp == kConfigSaveTimerId) {
                FlushConfigSave();
                return 0;
            }
            if (wp == kSmoothFadeTimerId) {
                OnFadeTimerTick();
                return 0;
            }
            if (wp == kFluxScheduleTimerId) {
                EvaluateFluxScheduleNow();
                ArmFluxScheduleTimer();
                return 0;
            }
            break;

        case WM_DISPLAYCHANGE:
            worker_.RequestRefresh(cfg_.restoreOnResume, 500);
            return 0;

        case WM_DEVICECHANGE:
            if (wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE || wp == DBT_DEVNODES_CHANGED) {
                worker_.RequestRefresh(cfg_.restoreOnResume, 700);
            }
            return 0;

        case WM_POWERBROADCAST:
            if (wp == PBT_APMSUSPEND) {
                displayAsleep_ = true;
                CancelSmoothFade();
                powerMgr_.OnSuspend();
                FlushConfigSave();
                worker_.OnSuspend();
                return TRUE;
            }
            if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
                displayAsleep_ = false;
                powerMgr_.OnResume();
                worker_.OnResume(cfg_.restoreOnResume);
                ArmFluxScheduleTimer();
                return TRUE;
            }
            if (wp == PBT_POWERSETTINGCHANGE && lp != 0) {
                const auto* pbs = reinterpret_cast<const POWERBROADCAST_SETTING*>(lp);
                if (pbs->DataLength >= sizeof(DWORD)) {
                    const DWORD state = *reinterpret_cast<const DWORD*>(pbs->Data);
                    if (state == 0) {
                        displayAsleep_ = true;
                        worker_.OnSuspend();
                    } else if (displayAsleep_) {
                        displayAsleep_ = false;
                        worker_.OnResume(cfg_.restoreOnResume);
                    }
                }
                return TRUE;
            }
            break;

        case WM_SETTINGCHANGE:
            tray_.UpdateThemeAndDpi();
            popup_.RefreshTheme();
            return 0;

        case WM_QUERYENDSESSION:
            FlushConfigSave();
            return TRUE;

        case WM_ENDSESSION:
            if (wp) Shutdown();
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hostHwnd_, msg, wp, lp);
}

} // namespace bm
