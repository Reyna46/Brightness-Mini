#pragma once

#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

namespace bm {

struct DisplayModeOption {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t refreshHz = 60;
};

struct DisplaySettingsSnapshot {
    bool                       valid = false;
    uint32_t                   currentWidth = 0;
    uint32_t                   currentHeight = 0;
    uint32_t                   currentRefreshHz = 60;
    DWORD                      currentOrientation = DMDO_DEFAULT;
    uint32_t                   dpiScalePercent = 100;
    bool                       hdrSupported = false;
    bool                       hdrEnabled = false;
    std::vector<DisplayModeOption> supportedModes;
};

struct DisplayModeBackup {
    std::wstring deviceName;
    DEVMODEW     originalMode{};
    bool         valid = false;
};

// Enumerates current and supported display modes, refresh rates, orientation, documented DPI scaling, and HDR state.
DisplaySettingsSnapshot QueryWindowsDisplaySettings(
    const std::wstring& deviceName,
    HMONITOR hMonitor,
    bool hasDisplayConfigIds,
    LUID adapterId,
    UINT32 targetId);

// Toggle HDR via documented DISPLAYCONFIG_DEVICE_INFO_SET_ADVANCED_COLOR_STATE.
bool SetMonitorHdrEnabled(LUID adapterId, UINT32 targetId, bool enable);

// Safely test (CDS_TEST) and temporarily apply resolution / refresh / orientation without committing to registry.
// Use CommitDisplayMode() after user confirms, or RollbackDisplayMode() on cancel/timeout.
bool ApplyDisplayModeTemporary(
    const std::wstring& deviceName,
    uint32_t width,
    uint32_t height,
    uint32_t refreshHz,
    DWORD orientation,
    DisplayModeBackup& outBackup);

bool CommitDisplayMode(
    const std::wstring& deviceName,
    uint32_t width,
    uint32_t height,
    uint32_t refreshHz,
    DWORD orientation);

bool RollbackDisplayMode(const DisplayModeBackup& backup);

// Safely set the specified display as the Windows Primary Display (re-origins all active displays atomically).
bool SetPrimaryDisplaySafe(const std::wstring& targetDeviceName);

// Open Windows' official Display Scaling settings page (documented URI, avoids undocumented DPI structs).
void OpenWindowsDisplayScalingSettings();

const wchar_t* OrientationLabel(DWORD orientation) noexcept;

} // namespace bm
