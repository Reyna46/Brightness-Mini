#pragma once

#include "core/types.h"
#include <windows.h>
#include <lowlevelmonitorconfigurationapi.h>
#include <physicalmonitorenumerationapi.h>
#include <string>
#include <vector>

namespace bm {

constexpr BYTE kVcpCodeBrightness = 0x10;

// RAII owner for PHYSICAL_MONITOR handles obtained via GetPhysicalMonitorsFromHMONITOR.
// Guarantees DestroyPhysicalMonitors is always called to prevent handle/memory leaks.
class PhysicalMonitorGroup {
public:
    PhysicalMonitorGroup() = default;
    ~PhysicalMonitorGroup();

    PhysicalMonitorGroup(const PhysicalMonitorGroup&) = delete;
    PhysicalMonitorGroup& operator=(const PhysicalMonitorGroup&) = delete;

    PhysicalMonitorGroup(PhysicalMonitorGroup&& other) noexcept;
    PhysicalMonitorGroup& operator=(PhysicalMonitorGroup&& other) noexcept;

    bool Open(HMONITOR hMonitor);
    void Close() noexcept;

    bool Empty() const noexcept { return monitors_.empty(); }
    size_t Count() const noexcept { return monitors_.size(); }
    // Note: Windows dxva2.dll physical monitor handles are 0-based indices, so HANDLE(0) is VALID!
    // Always check !Empty() before using PrimaryHandle().
    HANDLE PrimaryHandle() const noexcept {
        return monitors_.empty() ? INVALID_HANDLE_VALUE : monitors_[0].hPhysicalMonitor;
    }
    const std::vector<PHYSICAL_MONITOR>& Handles() const noexcept { return monitors_; }

private:
    std::vector<PHYSICAL_MONITOR> monitors_;
};

struct DxvaProbeResult {
    bool          supported = false;
    ControlMethod method = ControlMethod::Unknown;
    uint32_t      rawMin = 0;
    uint32_t      rawMax = 100;
    uint32_t      rawCurrent = 50;
    DWORD         highLevelError = 0;
    DWORD         vcpError = 0;
};

// Probes an open physical monitor handle using high-level Dxva2 first, then VCP 0x10 fallback.
DxvaProbeResult ProbeDxvaHandle(HANDLE hPhysicalMonitor) noexcept;

// Sets normalized 0..100 brightness using the detected method (with automatic VCP 0x10 fallback).
bool SetDxvaHandleBrightness(
    HANDLE hPhysicalMonitor,
    ControlMethod& methodInOut,
    uint32_t rawMin,
    uint32_t rawMax,
    int normalizedPercent) noexcept;

// Low-level MCCS / VCP helpers (safe with HANDLE(0)).
bool QueryCapabilitiesString(HANDLE hPhysicalMonitor, std::string& outCaps);
bool ReadVcpFeature(HANDLE hPhysicalMonitor, uint8_t vcpCode,
                    uint32_t& outCur, uint32_t& outMax, MC_VCP_CODE_TYPE& outType) noexcept;
bool WriteVcpFeature(HANDLE hPhysicalMonitor, uint8_t vcpCode, uint32_t value) noexcept;

// Full lazy Capability Discovery Engine probe: parses MCCS string + verifies real hardware values.
bool DiscoverMonitorCapabilities(HANDLE hPhysicalMonitor, const MonitorInfo& mon, MonitorCapabilitySet& out);

// Read current hardware values of all verified writable features to support backup & restore.
bool CaptureMonitorVcpSnapshot(HANDLE hPhysicalMonitor, const MonitorCapabilitySet& caps, MonitorVcpSnapshot& out);
bool RestoreMonitorVcpSnapshot(HANDLE hPhysicalMonitor, const MonitorVcpSnapshot& snap);

} // namespace bm
