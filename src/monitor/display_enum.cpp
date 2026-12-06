#include "monitor/display_enum.h"
#include "monitor/edid_parser.h"

#include <windows.h>
#include <algorithm>
#include <vector>

namespace bm {

namespace {

struct DisplayConfigTargetMeta {
    std::wstring gdiDeviceName;
    std::wstring friendlyName;
    std::wstring monitorDevicePath;
    std::wstring connectionType;
    LUID         adapterId{};
    UINT32       targetId = 0;
    bool         isInternal = false;
};

bool IsInternalTechnology(DISPLAYCONFIG_VIDEO_OUTPUT_TECHNOLOGY tech) noexcept {
    switch (tech) {
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL:
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS:
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED:
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED:
            return true;
        default:
            return false;
    }
}

const wchar_t* ConnectionTechLabel(DISPLAYCONFIG_VIDEO_OUTPUT_TECHNOLOGY tech) noexcept {
    switch (tech) {
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_HD15:                 return L"VGA";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DVI:                  return L"DVI";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_HDMI:                 return L"HDMI";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EXTERNAL: return L"DisplayPort";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED: return L"Internal eDP";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS:                 return L"Internal LVDS";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL:             return L"Internal Display";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EXTERNAL:         return L"UDI External";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED:         return L"Internal UDI";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INDIRECT_WIRED:       return L"USB / Indirect Wired";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INDIRECT_VIRTUAL:     return L"Virtual Display";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_MIRACAST:             return L"Miracast / Wireless";
        default:                                                   return L"External";
    }
}

std::vector<DisplayConfigTargetMeta> QueryDisplayConfigMeta() {
    std::vector<DisplayConfigTargetMeta> result;

    UINT32 pathCount = 0;
    UINT32 modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS || pathCount == 0) {
        return result;
    }

    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) != ERROR_SUCCESS) {
        return result;
    }

    result.reserve(pathCount);
    for (UINT32 i = 0; i < pathCount; ++i) {
        const auto& path = paths[i];

        DISPLAYCONFIG_SOURCE_DEVICE_NAME srcName{};
        srcName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        srcName.header.size = sizeof(srcName);
        srcName.header.adapterId = path.sourceInfo.adapterId;
        srcName.header.id = path.sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&srcName.header) != ERROR_SUCCESS) {
            continue;
        }

        DISPLAYCONFIG_TARGET_DEVICE_NAME tgtName{};
        tgtName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        tgtName.header.size = sizeof(tgtName);
        tgtName.header.adapterId = path.targetInfo.adapterId;
        tgtName.header.id = path.targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&tgtName.header) != ERROR_SUCCESS) {
            continue;
        }

        DisplayConfigTargetMeta meta;
        meta.gdiDeviceName = srcName.viewGdiDeviceName;
        if (tgtName.flags.friendlyNameFromEdid && tgtName.monitorFriendlyDeviceName[0] != L'\0') {
            meta.friendlyName = tgtName.monitorFriendlyDeviceName;
        }
        if (tgtName.monitorDevicePath[0] != L'\0') {
            meta.monitorDevicePath = tgtName.monitorDevicePath;
        }
        meta.adapterId = path.targetInfo.adapterId;
        meta.targetId = path.targetInfo.id;
        meta.isInternal = IsInternalTechnology(tgtName.outputTechnology);
        meta.connectionType = ConnectionTechLabel(tgtName.outputTechnology);
        result.push_back(std::move(meta));
    }
    return result;
}

struct EnumContext {
    std::vector<MonitorInfo> monitors;
    std::vector<DisplayConfigTargetMeta> dcMeta;
};

BOOL CALLBACK MonitorEnumProc(HMONITOR hMon, HDC, LPRECT, LPARAM lParam) {
    auto* ctx = reinterpret_cast<EnumContext*>(lParam);
    if (!ctx) return FALSE;

    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) {
        return TRUE;
    }

    MonitorInfo info;
    info.hMonitor = hMon;
    info.bounds = mi.rcMonitor;
    info.isPrimary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    info.deviceName = mi.szDevice;

    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof(dd);
    if (EnumDisplayDevicesW(mi.szDevice, 0, &dd, EDD_GET_DEVICE_INTERFACE_NAME)) {
        info.deviceId = dd.DeviceID;
        if (dd.DeviceString[0] != L'\0') {
            info.friendlyName = dd.DeviceString;
        }
    }

    for (const auto& meta : ctx->dcMeta) {
        if (_wcsicmp(meta.gdiDeviceName.c_str(), info.deviceName.c_str()) == 0) {
            if (!meta.friendlyName.empty()) {
                info.friendlyName = meta.friendlyName;
            }
            if (!meta.monitorDevicePath.empty()) {
                info.deviceId = meta.monitorDevicePath;
            }
            info.adapterId = meta.adapterId;
            info.targetId = meta.targetId;
            info.hasDisplayConfigIds = true;
            info.isInternal = meta.isInternal;
            info.connectionType = meta.connectionType;
            break;
        }
    }

    // Parse EDID metadata from read-only registry (manufacturer, model, serial, native timing, hash)
    if (!info.deviceId.empty()) {
        ReadEdidForDevicePath(info.deviceId, info.edid);
    }

    // Build stable persistent monitor ID
    if (!info.deviceId.empty()) {
        info.id = info.deviceId;
    } else if (info.edid.valid && !info.edid.hardwareId.empty()) {
        info.id = info.edid.hardwareId;
    } else {
        info.id = info.deviceName;
    }

    if (info.friendlyName.empty() || info.friendlyName == L"Generic PnP Monitor") {
        if (info.edid.valid && !info.edid.modelName.empty()) {
            info.friendlyName = info.edid.modelName;
        } else if (info.isInternal) {
            info.friendlyName = L"Built-in Display";
        } else {
            wchar_t fallback[32]{};
            wsprintfW(fallback, L"Display %u", static_cast<unsigned>(ctx->monitors.size() + 1));
            info.friendlyName = fallback;
        }
    }

    ctx->monitors.push_back(std::move(info));
    return TRUE;
}

} // namespace

std::vector<MonitorInfo> EnumerateDisplayMonitors() {
    EnumContext ctx;
    ctx.dcMeta = QueryDisplayConfigMeta();
    EnumDisplayMonitors(nullptr, nullptr, MonitorEnumProc, reinterpret_cast<LPARAM>(&ctx));

    std::stable_sort(ctx.monitors.begin(), ctx.monitors.end(), [](const MonitorInfo& a, const MonitorInfo& b) {
        if (a.isPrimary != b.isPrimary) return a.isPrimary > b.isPrimary;
        if (a.bounds.left != b.bounds.left) return a.bounds.left < b.bounds.left;
        return a.bounds.top < b.bounds.top;
    });

    return ctx.monitors;
}

} // namespace bm
