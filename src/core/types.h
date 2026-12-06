#pragma once

#include <windows.h>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace bm {

// Custom application messages delivered to the hidden controller window
constexpr UINT WM_APP_TRAY_CALLBACK      = WM_APP + 1;
constexpr UINT WM_APP_MONITORS_UPDATED   = WM_APP + 2;
constexpr UINT WM_APP_BRIGHTNESS_APPLIED = WM_APP + 3;
constexpr UINT WM_APP_SHOW_POPUP         = WM_APP + 4;
constexpr UINT WM_APP_TRAY_WHEEL         = WM_APP + 5;
constexpr UINT WM_APP_SETTINGS_CLOSED    = WM_APP + 6;
constexpr UINT WM_APP_SETTINGS_SAVED     = WM_APP + 7;
constexpr UINT WM_APP_CAPS_READY         = WM_APP + 8;
constexpr UINT WM_APP_VCP_APPLIED        = WM_APP + 9;
constexpr UINT WM_APP_SNAPSHOT_READY     = WM_APP + 10;

constexpr wchar_t kHostWindowClass[]     = L"BrightnessMini_HostWnd";
constexpr wchar_t kPopupWindowClass[]    = L"BrightnessMini_PopupWnd";
constexpr wchar_t kOverlayWindowClass[]  = L"BrightnessMini_OverlayWnd";
constexpr wchar_t kSingleInstanceMutex[] = L"Local\\BrightnessMini_SingleInstance_Mutex_v1";

enum class ControlMethod : uint8_t {
    Unknown = 0,
    DxvaHighLevel,   // GetMonitorBrightness / SetMonitorBrightness
    DdcVcp0x10,      // Low-level VCP 0x10 (Luminance) via Dxva2
    WmiInternal,     // WMI root\wmi WmiMonitorBrightnessMethods
    SoftwareOnly     // Fallback software dimming overlay when hardware control unavailable
};

inline const wchar_t* ControlMethodLabel(ControlMethod m) noexcept {
    switch (m) {
        case ControlMethod::DxvaHighLevel: return L"DDC/CI";
        case ControlMethod::DdcVcp0x10:    return L"VCP 0x10";
        case ControlMethod::WmiInternal:   return L"WMI";
        case ControlMethod::SoftwareOnly:  return L"Overlay";
        default:                           return L"N/A";
    }
}

struct EdidInfo {
    bool         valid = false;
    std::wstring manufacturerCode;  // 3-letter PNP ID e.g. L"AOC", L"HWP"
    std::wstring manufacturerName;  // Human-readable OEM name
    std::wstring modelName;         // Descriptor 0xFC
    std::wstring serialNumber;      // Descriptor 0xFF or 32-bit serial hex
    std::wstring hardwareId;        // Combined stable hardware key e.g. AOC_B458_SERIAL
    uint16_t     productCode = 0;
    uint8_t      mfgWeek = 0;
    uint16_t     mfgYear = 0;
    uint32_t     nativeWidth = 0;
    uint32_t     nativeHeight = 0;
    uint64_t     edidHash = 0;      // 64-bit FNV-1a hash for capability cache validation
};

enum class VcpCapabilityStatus : uint8_t {
    Unsupported = 0,
    Supported,
    Unverified,
    ReadOnly,
    Writable
};

inline const wchar_t* VcpStatusLabel(VcpCapabilityStatus st) noexcept {
    switch (st) {
        case VcpCapabilityStatus::Writable:    return L"Writable";
        case VcpCapabilityStatus::ReadOnly:    return L"Read-Only";
        case VcpCapabilityStatus::Supported:   return L"Supported";
        case VcpCapabilityStatus::Unverified:  return L"Unverified";
        default:                               return L"Unsupported";
    }
}

enum class VcpCategory : uint8_t {
    Image = 0,
    Color,
    Gaming,
    Audio,
    Input,
    Power,
    Osd,
    System
};

struct VcpFeatureInfo {
    uint8_t              code = 0;
    std::wstring         name;
    VcpCategory          category = VcpCategory::Image;
    VcpCapabilityStatus  status = VcpCapabilityStatus::Unsupported;
    bool                 isContinuous = true;  // true = slider (C), false = discrete list (NC)
    bool                 isWriteOnly = false;  // e.g. 0x04 Factory Reset
    bool                 inCapsString = false; // Advertised in MCCS capabilities string
    uint32_t             currentValue = 0;
    uint32_t             maxValue = 100;
    std::vector<uint32_t> allowedValues;       // Discrete values parsed from caps string
    std::wstring         note;
};

struct MonitorCapabilitySet {
    std::wstring                monitorId;
    uint64_t                    edidHash = 0;
    bool                        probed = false;
    bool                        fromCache = false;
    std::string                 rawCapsString;
    std::wstring                mccsVersion;
    std::wstring                firmwareVersion;
    std::wstring                modelFromCaps;
    DWORD                       capsFlags = 0;
    DWORD                       colorTempFlags = 0;
    std::vector<VcpFeatureInfo> features;
    std::vector<std::string>    skippedVendorTokens;

    const VcpFeatureInfo* FindFeature(uint8_t code) const noexcept {
        for (const auto& f : features) {
            if (f.code == code) return &f;
        }
        return nullptr;
    }

    VcpFeatureInfo* FindFeature(uint8_t code) noexcept {
        for (auto& f : features) {
            if (f.code == code) return &f;
        }
        return nullptr;
    }

    bool IsWritableOrSupported(uint8_t code) const noexcept {
        if (const auto* f = FindFeature(code)) {
            return f->status == VcpCapabilityStatus::Writable ||
                   f->status == VcpCapabilityStatus::Supported;
        }
        return false;
    }
};

struct MonitorVcpSnapshot {
    std::wstring                               monitorId;
    uint64_t                                   capturedAtMs = 0;
    std::vector<std::pair<uint8_t, uint32_t>>  values;
};

struct MonitorInfo {
    std::wstring id;            // Stable persistent ID (device path / EDID hardware key)
    std::wstring friendlyName;  // DisplayConfig / EDID friendly name
    std::wstring customName;    // User-defined custom display name (empty = use friendlyName)
    std::wstring deviceName;    // e.g. \\.\DISPLAY1
    std::wstring deviceId;      // Monitor device interface / PnP ID
    std::wstring connectionType;// e.g. DisplayPort, HDMI, DVI, Internal eDP
    HMONITOR     hMonitor = nullptr;
    LUID         adapterId{};
    UINT32       targetId = 0;
    bool         hasDisplayConfigIds = false;
    RECT         bounds{};      // Virtual desktop coordinates
    bool         isPrimary = false;
    bool         isInternal = false;
    bool         hidden = false;

    // Per-monitor limits & control flags
    int          minBrightness = 0;
    int          maxBrightness = 100;
    bool         controlEnabled = true;
    bool         syncSelected = true;

    EdidInfo     edid;

    ControlMethod method = ControlMethod::Unknown;
    bool          hardwareSupported = false;
    bool          available = true;
    uint32_t      rawMin = 0;
    uint32_t      rawMax = 100;
    uint32_t      rawCurrent = 50;
    std::vector<uint8_t> wmiLevels; // Discrete WMI levels if method == WmiInternal

    int  brightness = 100;      // Normalized 0..100 hardware brightness (or virtual 0..100 for SoftwareOnly)
    int  softwareDim = 0;       // Extra software dimming 0..80 (percent darkening below hardware min)
    bool hasError = false;
    std::wstring statusNote;

    const std::wstring& DisplayTitle() const noexcept {
        return customName.empty() ? friendlyName : customName;
    }
};

enum class HotkeyId : int {
    BrightnessUp   = 1,
    BrightnessDown = 2,
    PresetNight    = 3,
    PresetWork     = 4,
    PresetDay      = 5,
    RecoverDimming = 6
};

struct HotkeyBinding {
    HotkeyId id = HotkeyId::BrightnessUp;
    UINT     modifiers = 0; // MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN
    UINT     vk = 0;        // Virtual key code (0 = disabled)
    bool     enabled = true;
};

struct PresetValues {
    int night   = 20;
    int reading = 45;
    int work    = 65;
    int gaming  = 85;
    int day     = 100;
};

struct ProfileMonitorEntry {
    std::wstring monitorId;
    int          brightness = 100;
    int          softwareDim = 0;
    bool         hasContrast = false;
    uint32_t     contrast = 50;
    bool         hasSharpness = false;
    uint32_t     sharpness = 50;
    bool         hasColorTemp = false;
    uint32_t     colorTemp = 0;
    bool         hasVolume = false;
    uint32_t     volume = 50;
};

struct MonitorProfile {
    std::wstring                     name;
    std::vector<ProfileMonitorEntry> entries;
};

enum class PcPowerAction : uint8_t {
    None = 0,
    Shutdown,
    Restart,
    Sleep,
    Hibernate,
    Lock
};

inline const wchar_t* PcPowerActionLabel(PcPowerAction a) noexcept {
    switch (a) {
        case PcPowerAction::Shutdown:  return L"Shutdown";
        case PcPowerAction::Restart:   return L"Restart";
        case PcPowerAction::Sleep:     return L"Sleep";
        case PcPowerAction::Hibernate: return L"Hibernate";
        case PcPowerAction::Lock:      return L"Lock Windows";
        default:                       return L"None";
    }
}

struct PowerPreferences {
    int  inactivityOffMinutes = 0; // 0 = disabled
    int  pcWarningSeconds = 60;    // Pre-shutdown/restart warning countdown
    bool notifyBeforeAction = true;
};

struct FluxConfig {
    bool enabled = false;        // f.lux-style warm color temperature filter active
    int  kelvin = 3400;          // Active manual / night warmth (1900K..6500K)
    bool autoSchedule = false;   // Automatic sunset -> sunrise warmth schedule
    int  sunsetHour = 20;
    int  sunsetMinute = 0;
    int  sunriseHour = 7;
    int  sunriseMinute = 0;
    int  nightKelvin = 3200;
};

struct MonitorSavedState {
    std::wstring id;
    int          brightness = 100;
    int          softwareDim = 0;
    bool         hidden = false;
    std::wstring customName;
    int          minBrightness = 0;
    int          maxBrightness = 100;
    bool         controlEnabled = true;
    bool         syncSelected = true;
};

struct AppConfig {
    PresetValues presets;
    int          stepSize = 5;
    int          wheelStep = 5;
    bool         ecoMode = false; // Ultra Low Resource Mode
    bool         enableSoftwareDimming = false;
    bool         smoothTransitions = true;
    bool         syncOnPopupOpen = true;
    bool         enableTransparency = true;
    bool         restoreOnStartup = true;
    bool         restoreOnResume = true;
    bool         runAtStartup = false;
    bool         hotkeysEnabled = true;

    PowerPreferences power;
    FluxConfig       flux;

    HotkeyBinding hkBrightnessUp   { HotkeyId::BrightnessUp,   MOD_CONTROL | MOD_ALT, VK_UP,   true };
    HotkeyBinding hkBrightnessDown { HotkeyId::BrightnessDown, MOD_CONTROL | MOD_ALT, VK_DOWN, true };
    HotkeyBinding hkPresetNight    { HotkeyId::PresetNight,    MOD_CONTROL | MOD_ALT, '1',     true };
    HotkeyBinding hkPresetWork     { HotkeyId::PresetWork,     MOD_CONTROL | MOD_ALT, '2',     true };
    HotkeyBinding hkPresetDay      { HotkeyId::PresetDay,      MOD_CONTROL | MOD_ALT, '3',     true };
    HotkeyBinding hkRecoverDimming { HotkeyId::RecoverDimming, MOD_CONTROL | MOD_ALT, VK_BACK, true };

    std::vector<MonitorSavedState> monitors;
    std::vector<MonitorProfile>    profiles;

    MonitorSavedState* FindMonitorState(const std::wstring& monitorId) noexcept {
        for (auto& m : monitors) {
            if (m.id == monitorId) return &m;
        }
        return nullptr;
    }

    const MonitorSavedState* FindMonitorState(const std::wstring& monitorId) const noexcept {
        for (const auto& m : monitors) {
            if (m.id == monitorId) return &m;
        }
        return nullptr;
    }

    void SetMonitorState(const std::wstring& monitorId, int brightness, int softwareDim) {
        if (auto* existing = FindMonitorState(monitorId)) {
            existing->brightness = brightness;
            existing->softwareDim = softwareDim;
            return;
        }
        MonitorSavedState st{};
        st.id = monitorId;
        st.brightness = brightness;
        st.softwareDim = softwareDim;
        monitors.push_back(std::move(st));
    }

    void SetMonitorPrefs(const std::wstring& monitorId, bool hidden, const std::wstring& customName,
                         int minBr = 0, int maxBr = 100, bool ctrlEnabled = true, bool syncSel = true) {
        if (auto* existing = FindMonitorState(monitorId)) {
            existing->hidden = hidden;
            existing->customName = customName;
            existing->minBrightness = minBr;
            existing->maxBrightness = maxBr;
            existing->controlEnabled = ctrlEnabled;
            existing->syncSelected = syncSel;
            return;
        }
        MonitorSavedState st{};
        st.id = monitorId;
        st.hidden = hidden;
        st.customName = customName;
        st.minBrightness = minBr;
        st.maxBrightness = maxBr;
        st.controlEnabled = ctrlEnabled;
        st.syncSelected = syncSel;
        monitors.push_back(std::move(st));
    }
};

} // namespace bm
