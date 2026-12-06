#include "monitor/dxva_backend.h"
#include "core/brightness_math.h"
#include "monitor/mccs_capabilities.h"

#include <highlevelmonitorconfigurationapi.h>
#include <lowlevelmonitorconfigurationapi.h>

namespace bm {

PhysicalMonitorGroup::~PhysicalMonitorGroup() {
    Close();
}

PhysicalMonitorGroup::PhysicalMonitorGroup(PhysicalMonitorGroup&& other) noexcept
    : monitors_(std::move(other.monitors_)) {
    other.monitors_.clear();
}

PhysicalMonitorGroup& PhysicalMonitorGroup::operator=(PhysicalMonitorGroup&& other) noexcept {
    if (this != &other) {
        Close();
        monitors_ = std::move(other.monitors_);
        other.monitors_.clear();
    }
    return *this;
}

bool PhysicalMonitorGroup::Open(HMONITOR hMonitor) {
    Close();
    if (!hMonitor) return false;

    DWORD count = 0;
    if (!GetNumberOfPhysicalMonitorsFromHMONITOR(hMonitor, &count) || count == 0 || count > 16) {
        return false;
    }

    monitors_.resize(count);
    if (!GetPhysicalMonitorsFromHMONITOR(hMonitor, count, monitors_.data())) {
        monitors_.clear();
        return false;
    }
    return true;
}

void PhysicalMonitorGroup::Close() noexcept {
    if (!monitors_.empty()) {
        DestroyPhysicalMonitors(static_cast<DWORD>(monitors_.size()), monitors_.data());
        monitors_.clear();
    }
}

DxvaProbeResult ProbeDxvaHandle(HANDLE hPhysicalMonitor) noexcept {
    DxvaProbeResult res{};
    if (hPhysicalMonitor == INVALID_HANDLE_VALUE) return res;

    for (int attempt = 0; attempt < 2; ++attempt) {
        DWORD minB = 0, curB = 0, maxB = 0;
        SetLastError(0);
        if (GetMonitorBrightness(hPhysicalMonitor, &minB, &curB, &maxB) && maxB > minB) {
            res.supported = true;
            res.method = ControlMethod::DxvaHighLevel;
            res.rawMin = minB;
            res.rawMax = maxB;
            res.rawCurrent = curB;
            res.highLevelError = 0;
            return res;
        }
        res.highLevelError = GetLastError();
        if (attempt == 0) Sleep(25);
    }

    for (int attempt = 0; attempt < 2; ++attempt) {
        MC_VCP_CODE_TYPE vcpType = MC_SET_PARAMETER;
        DWORD curVcp = 0, maxVcp = 0;
        SetLastError(0);
        if (GetVCPFeatureAndVCPFeatureReply(hPhysicalMonitor, kVcpCodeBrightness, &vcpType, &curVcp, &maxVcp) && maxVcp > 0) {
            res.supported = true;
            res.method = ControlMethod::DdcVcp0x10;
            res.rawMin = 0;
            res.rawMax = maxVcp;
            res.rawCurrent = curVcp;
            res.vcpError = 0;
            return res;
        }
        res.vcpError = GetLastError();
        if (attempt == 0) Sleep(25);
    }

    return res;
}

bool SetDxvaHandleBrightness(
    HANDLE hPhysicalMonitor,
    ControlMethod& methodInOut,
    uint32_t rawMin,
    uint32_t rawMax,
    int normalizedPercent) noexcept {
    if (hPhysicalMonitor == INVALID_HANDLE_VALUE) return false;

    const DWORD rawValue = static_cast<DWORD>(NormalizedToRaw(normalizedPercent, rawMin, rawMax));

    if (methodInOut == ControlMethod::DxvaHighLevel) {
        if (SetMonitorBrightness(hPhysicalMonitor, rawValue)) {
            return true;
        }
        if (SetVCPFeature(hPhysicalMonitor, kVcpCodeBrightness, rawValue)) {
            methodInOut = ControlMethod::DdcVcp0x10;
            return true;
        }
        return false;
    }

    if (methodInOut == ControlMethod::DdcVcp0x10) {
        if (SetVCPFeature(hPhysicalMonitor, kVcpCodeBrightness, rawValue)) {
            return true;
        }
        if (SetMonitorBrightness(hPhysicalMonitor, rawValue)) {
            methodInOut = ControlMethod::DxvaHighLevel;
            return true;
        }
        return false;
    }

    return false;
}

bool QueryCapabilitiesString(HANDLE hPhysicalMonitor, std::string& outCaps) {
    outCaps.clear();
    if (hPhysicalMonitor == INVALID_HANDLE_VALUE) return false;

    DWORD len = 0;
    if (!GetCapabilitiesStringLength(hPhysicalMonitor, &len) || len == 0 || len > 16384) {
        return false;
    }

    std::string buf(len, '\0');
    if (!CapabilitiesRequestAndCapabilitiesReply(hPhysicalMonitor, buf.data(), len)) {
        return false;
    }
    // Strip trailing NULs
    while (!buf.empty() && buf.back() == '\0') {
        buf.pop_back();
    }
    outCaps = std::move(buf);
    return !outCaps.empty();
}

bool ReadVcpFeature(HANDLE hPhysicalMonitor, uint8_t vcpCode,
                    uint32_t& outCur, uint32_t& outMax, MC_VCP_CODE_TYPE& outType) noexcept {
    if (hPhysicalMonitor == INVALID_HANDLE_VALUE) return false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        DWORD cur = 0, mx = 0;
        MC_VCP_CODE_TYPE vt = MC_SET_PARAMETER;
        if (GetVCPFeatureAndVCPFeatureReply(hPhysicalMonitor, vcpCode, &vt, &cur, &mx)) {
            outCur = cur;
            outMax = mx;
            outType = vt;
            return true;
        }
        if (attempt == 0) Sleep(20);
    }
    return false;
}

bool WriteVcpFeature(HANDLE hPhysicalMonitor, uint8_t vcpCode, uint32_t value) noexcept {
    if (hPhysicalMonitor == INVALID_HANDLE_VALUE) return false;
    if (SetVCPFeature(hPhysicalMonitor, vcpCode, static_cast<DWORD>(value))) {
        return true;
    }
    Sleep(25);
    return SetVCPFeature(hPhysicalMonitor, vcpCode, static_cast<DWORD>(value)) != FALSE;
}

bool DiscoverMonitorCapabilities(HANDLE hPhysicalMonitor, const MonitorInfo& mon, MonitorCapabilitySet& out) {
    out = MonitorCapabilitySet{};
    out.monitorId = mon.id;
    out.edidHash = mon.edid.edidHash;
    out.probed = true;
    out.fromCache = false;

    if (hPhysicalMonitor == INVALID_HANDLE_VALUE) return false;

    // 1. Optional high-level GetMonitorCapabilities (many monitors fail this while DDC/CI still works)
    DWORD capsFlags = 0, ctFlags = 0;
    if (GetMonitorCapabilities(hPhysicalMonitor, &capsFlags, &ctFlags)) {
        out.capsFlags = capsFlags;
        out.colorTempFlags = ctFlags;
    }

    // 2. Query and parse MCCS capabilities string
    std::string rawCaps;
    const bool gotCaps = QueryCapabilitiesString(hPhysicalMonitor, rawCaps);
    if (gotCaps) {
        ParseMccsCapabilitiesString(rawCaps, out);
    }

    // 3. If capabilities string was missing/empty, probe only the safest standard core VCPs (never blind vendor scan!)
    if (out.features.empty()) {
        static constexpr uint8_t kSafeFallbackCodes[] = {
            vcp::kBrightness, vcp::kContrast, vcp::kSharpness,
            vcp::kColorTempPreset, vcp::kRedGain, vcp::kGreenGain, vcp::kBlueGain,
            vcp::kSpeakerVolume, vcp::kAudioMute, vcp::kInputSource, vcp::kPowerMode, vcp::kVcpVersion
        };
        for (uint8_t code : kSafeFallbackCodes) {
            const auto* desc = FindStandardVcpDescriptor(code);
            if (!desc) continue;
            uint32_t cur = 0, mx = 0;
            MC_VCP_CODE_TYPE vt = MC_SET_PARAMETER;
            if (ReadVcpFeature(hPhysicalMonitor, code, cur, mx, vt)) {
                VcpFeatureInfo fi{};
                fi.code = code;
                fi.name = desc->name;
                fi.category = desc->category;
                fi.isContinuous = desc->isContinuous;
                fi.isWriteOnly = desc->isWriteOnly;
                fi.inCapsString = false;
                fi.status = desc->isReadOnly ? VcpCapabilityStatus::ReadOnly : VcpCapabilityStatus::Writable;
                fi.currentValue = cur;
                fi.maxValue = mx;
                out.features.push_back(std::move(fi));
            }
        }
    } else {
        // 4. Verify each advertised non-write-only standard VCP by reading its actual hardware value!
        for (auto& f : out.features) {
            if (f.isWriteOnly) {
                f.status = VcpCapabilityStatus::Writable;
                continue;
            }
            uint32_t cur = 0, mx = 0;
            MC_VCP_CODE_TYPE vt = MC_SET_PARAMETER;
            if (ReadVcpFeature(hPhysicalMonitor, f.code, cur, mx, vt)) {
                f.currentValue = cur;
                f.maxValue = mx;
                const auto* desc = FindStandardVcpDescriptor(f.code);
                if (desc && desc->isReadOnly) {
                    f.status = VcpCapabilityStatus::ReadOnly;
                } else {
                    f.status = VcpCapabilityStatus::Writable;
                }

                // Decode firmware & MCCS version fields cleanly
                if (f.code == vcp::kFirmwareVersion) {
                    wchar_t fb[32]{};
                    wsprintfW(fb, L"%u.%u (0x%04X)", (cur >> 8) & 0xFF, cur & 0xFF, cur);
                    out.firmwareVersion = fb;
                } else if (f.code == vcp::kVcpVersion && out.mccsVersion.empty()) {
                    wchar_t vb[32]{};
                    wsprintfW(vb, L"%u.%u", (cur >> 8) & 0xFF, cur & 0xFF);
                    out.mccsVersion = vb;
                }
            } else {
                // Advertised in capabilities string but did not respond to read -> mark Unverified
                f.status = VcpCapabilityStatus::Unverified;
            }
        }
    }

    return !out.features.empty() || gotCaps;
}

bool CaptureMonitorVcpSnapshot(HANDLE hPhysicalMonitor, const MonitorCapabilitySet& caps, MonitorVcpSnapshot& out) {
    out = MonitorVcpSnapshot{};
    out.monitorId = caps.monitorId;
    out.capturedAtMs = GetTickCount64();
    if (hPhysicalMonitor == INVALID_HANDLE_VALUE) return false;

    for (const auto& f : caps.features) {
        if (f.isWriteOnly || f.status != VcpCapabilityStatus::Writable) continue;
        // Do not snapshot PowerMode (0xD6) or InputSource (0x60) for blind restore unless user explicitly wants it;
        // keep all picture/color/audio settings backed up cleanly.
        if (f.code == vcp::kPowerMode || f.code == vcp::kFactoryReset) continue;
        uint32_t cur = 0, mx = 0;
        MC_VCP_CODE_TYPE vt = MC_SET_PARAMETER;
        if (ReadVcpFeature(hPhysicalMonitor, f.code, cur, mx, vt)) {
            out.values.emplace_back(f.code, cur);
        }
    }
    return !out.values.empty();
}

bool RestoreMonitorVcpSnapshot(HANDLE hPhysicalMonitor, const MonitorVcpSnapshot& snap) {
    if (hPhysicalMonitor == INVALID_HANDLE_VALUE || snap.values.empty()) return false;
    bool allOk = true;
    for (const auto& kv : snap.values) {
        if (!WriteVcpFeature(hPhysicalMonitor, kv.first, kv.second)) {
            allOk = false;
        }
        Sleep(25);
    }
    return allOk;
}

} // namespace bm
