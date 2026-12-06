#include "monitor/windows_display_control.h"

#include <shellapi.h>
#include <shellscalingapi.h>
#include <algorithm>
#include <vector>

namespace bm {

const wchar_t* OrientationLabel(DWORD orientation) noexcept {
    switch (orientation) {
        case DMDO_90:  return L"Portrait (90°)";
        case DMDO_180: return L"Landscape Flipped (180°)";
        case DMDO_270: return L"Portrait Flipped (270°)";
        default:       return L"Landscape (0°)";
    }
}

DisplaySettingsSnapshot QueryWindowsDisplaySettings(
    const std::wstring& deviceName,
    HMONITOR hMonitor,
    bool hasDisplayConfigIds,
    LUID adapterId,
    UINT32 targetId) {
    DisplaySettingsSnapshot snap{};

    DEVMODEW cur{};
    cur.dmSize = sizeof(cur);
    if (EnumDisplaySettingsExW(deviceName.c_str(), ENUM_CURRENT_SETTINGS, &cur, 0)) {
        snap.valid = true;
        snap.currentWidth = cur.dmPelsWidth;
        snap.currentHeight = cur.dmPelsHeight;
        snap.currentRefreshHz = cur.dmDisplayFrequency;
        snap.currentOrientation = (cur.dmFields & DM_DISPLAYORIENTATION) ? cur.dmDisplayOrientation : DMDO_DEFAULT;
    }

    // Enumerate supported resolutions & refresh rates (32-bit color, deduplicated)
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    for (DWORD i = 0; EnumDisplaySettingsExW(deviceName.c_str(), i, &mode, 0); ++i) {
        if (mode.dmBitsPerPel < 32 || mode.dmPelsWidth < 800 || mode.dmPelsHeight < 600 || mode.dmDisplayFrequency < 23) {
            continue;
        }
        bool dup = false;
        for (const auto& m : snap.supportedModes) {
            if (m.width == mode.dmPelsWidth && m.height == mode.dmPelsHeight && m.refreshHz == mode.dmDisplayFrequency) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            snap.supportedModes.push_back(DisplayModeOption{ mode.dmPelsWidth, mode.dmPelsHeight, mode.dmDisplayFrequency });
        }
    }

    std::sort(snap.supportedModes.begin(), snap.supportedModes.end(),
              [](const DisplayModeOption& a, const DisplayModeOption& b) {
                  if (a.width != b.width) return a.width > b.width;
                  if (a.height != b.height) return a.height > b.height;
                  return a.refreshHz > b.refreshHz;
              });

    // Documented per-monitor DPI scaling via GetDpiForMonitor (shcore.dll)
    if (hMonitor) {
        UINT dpiX = 96, dpiY = 96;
        if (SUCCEEDED(GetDpiForMonitor(hMonitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) && dpiX >= 96) {
            snap.dpiScalePercent = (dpiX * 100U + 48U) / 96U;
        }
    }

    // Documented HDR / Advanced Color query via DisplayConfig
    if (hasDisplayConfigIds) {
        DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO aci{};
        aci.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO;
        aci.header.size = sizeof(aci);
        aci.header.adapterId = adapterId;
        aci.header.id = targetId;
        if (DisplayConfigGetDeviceInfo(&aci.header) == ERROR_SUCCESS) {
            snap.hdrSupported = (aci.advancedColorSupported != 0);
            snap.hdrEnabled = (aci.advancedColorEnabled != 0);
        }
    }

    return snap;
}

bool SetMonitorHdrEnabled(LUID adapterId, UINT32 targetId, bool enable) {
    DISPLAYCONFIG_SET_ADVANCED_COLOR_STATE state{};
    state.header.type = DISPLAYCONFIG_DEVICE_INFO_SET_ADVANCED_COLOR_STATE;
    state.header.size = sizeof(state);
    state.header.adapterId = adapterId;
    state.header.id = targetId;
    state.enableAdvancedColor = enable ? 1 : 0;
    return DisplayConfigSetDeviceInfo(&state.header) == ERROR_SUCCESS;
}

namespace {

bool PrepareTargetDevMode(const std::wstring& deviceName,
                          uint32_t width, uint32_t height, uint32_t refreshHz, DWORD orientation,
                          DEVMODEW& curMode, DEVMODEW& targetMode) {
    curMode = DEVMODEW{};
    curMode.dmSize = sizeof(curMode);
    if (!EnumDisplaySettingsExW(deviceName.c_str(), ENUM_CURRENT_SETTINGS, &curMode, 0)) {
        return false;
    }
    targetMode = curMode;

    const DWORD curOrient = (curMode.dmFields & DM_DISPLAYORIENTATION) ? curMode.dmDisplayOrientation : DMDO_DEFAULT;
    const bool curPortrait = (curOrient == DMDO_90 || curOrient == DMDO_270);
    const bool newPortrait = (orientation == DMDO_90 || orientation == DMDO_270);

    uint32_t targetW = width;
    uint32_t targetH = height;
    // Swap W/H when transitioning between landscape and portrait if caller passed landscape dimensions
    if (curPortrait != newPortrait) {
        if ((newPortrait && targetW > targetH) || (!newPortrait && targetH > targetW)) {
            std::swap(targetW, targetH);
        }
    }

    targetMode.dmPelsWidth = targetW;
    targetMode.dmPelsHeight = targetH;
    targetMode.dmDisplayFrequency = refreshHz;
    targetMode.dmDisplayOrientation = orientation;
    targetMode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY | DM_DISPLAYORIENTATION;
    return true;
}

} // namespace

bool ApplyDisplayModeTemporary(
    const std::wstring& deviceName,
    uint32_t width,
    uint32_t height,
    uint32_t refreshHz,
    DWORD orientation,
    DisplayModeBackup& outBackup) {
    outBackup = DisplayModeBackup{};
    DEVMODEW curMode{}, targetMode{};
    if (!PrepareTargetDevMode(deviceName, width, height, refreshHz, orientation, curMode, targetMode)) {
        return false;
    }

    // 1. Pre-validate with CDS_TEST before making any real display change
    if (ChangeDisplaySettingsExW(deviceName.c_str(), &targetMode, nullptr, CDS_TEST, nullptr) != DISP_CHANGE_SUCCESSFUL) {
        return false;
    }

    // 2. Apply temporarily (without CDS_UPDATEREGISTRY) so reboot/rollback is always safe
    if (ChangeDisplaySettingsExW(deviceName.c_str(), &targetMode, nullptr, 0, nullptr) != DISP_CHANGE_SUCCESSFUL) {
        return false;
    }

    outBackup.deviceName = deviceName;
    outBackup.originalMode = curMode;
    outBackup.valid = true;
    return true;
}

bool CommitDisplayMode(
    const std::wstring& deviceName,
    uint32_t width,
    uint32_t height,
    uint32_t refreshHz,
    DWORD orientation) {
    DEVMODEW curMode{}, targetMode{};
    if (!PrepareTargetDevMode(deviceName, width, height, refreshHz, orientation, curMode, targetMode)) {
        return false;
    }
    return ChangeDisplaySettingsExW(deviceName.c_str(), &targetMode, nullptr, CDS_UPDATEREGISTRY, nullptr) == DISP_CHANGE_SUCCESSFUL;
}

bool RollbackDisplayMode(const DisplayModeBackup& backup) {
    if (!backup.valid || backup.deviceName.empty()) return false;
    DEVMODEW dm = backup.originalMode;
    dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY | DM_DISPLAYORIENTATION;
    return ChangeDisplaySettingsExW(backup.deviceName.c_str(), &dm, nullptr, CDS_UPDATEREGISTRY, nullptr) == DISP_CHANGE_SUCCESSFUL;
}

bool SetPrimaryDisplaySafe(const std::wstring& targetDeviceName) {
    struct AttachedDisplay {
        std::wstring name;
        DEVMODEW     dm{};
    };
    std::vector<AttachedDisplay> active;
    LONG offsetX = 0, offsetY = 0;
    bool foundTarget = false;

    for (DWORD i = 0; ; ++i) {
        DISPLAY_DEVICEW dd{};
        dd.cb = sizeof(dd);
        if (!EnumDisplayDevicesW(nullptr, i, &dd, 0)) break;
        if (!(dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) continue;

        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (!EnumDisplaySettingsExW(dd.DeviceName, ENUM_CURRENT_SETTINGS, &dm, 0)) continue;

        if (_wcsicmp(dd.DeviceName, targetDeviceName.c_str()) == 0) {
            offsetX = dm.dmPosition.x;
            offsetY = dm.dmPosition.y;
            foundTarget = true;
        }
        active.push_back(AttachedDisplay{ dd.DeviceName, dm });
    }

    if (!foundTarget) return false;
    if (offsetX == 0 && offsetY == 0) return true; // Already primary

    for (auto& d : active) {
        d.dm.dmPosition.x -= offsetX;
        d.dm.dmPosition.y -= offsetY;
        d.dm.dmFields = DM_POSITION;
        DWORD flags = CDS_UPDATEREGISTRY | CDS_NORESET;
        if (_wcsicmp(d.name.c_str(), targetDeviceName.c_str()) == 0) {
            flags |= CDS_SET_PRIMARY;
        }
        ChangeDisplaySettingsExW(d.name.c_str(), &d.dm, nullptr, flags, nullptr);
    }

    return ChangeDisplaySettingsExW(nullptr, nullptr, nullptr, 0, nullptr) == DISP_CHANGE_SUCCESSFUL;
}

void OpenWindowsDisplayScalingSettings() {
    ShellExecuteW(nullptr, L"open", L"ms-settings:display", nullptr, nullptr, SW_SHOWNORMAL);
}

} // namespace bm
