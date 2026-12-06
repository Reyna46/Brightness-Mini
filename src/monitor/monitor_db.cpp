#include "monitor/monitor_db.h"
#include "monitor/mccs_capabilities.h"
#include <windows.h>

namespace bm {

bool LookupMonitorDbQuirks(const std::wstring& mfgCode, const std::wstring& model, MonitorDbEntry& out) {
    out = MonitorDbEntry{};
    if (_wcsicmp(mfgCode.c_str(), L"AOC") == 0) {
        out.manufacturerCode = L"AOC";
        out.modelPrefix = model;
        out.notes = L"Verified AOC MCCS 2.2: extended 6-hex vendor tokens safely skipped; VCP 0xDC exposes picture/gaming modes.";
        out.ignoreGetMonitorCapsFailure = true;
        return true;
    }
    if (_wcsicmp(mfgCode.c_str(), L"HWP") == 0 || _wcsicmp(mfgCode.c_str(), L"HPQ") == 0) {
        out.manufacturerCode = mfgCode;
        out.modelPrefix = model;
        out.notes = L"Verified HP MCCS 2.2: tolerates 'port(monitor)' capability string typo; exposes RGB black levels (0x6C/6E/70).";
        out.hasPortTypoQuirk = true;
        out.ignoreGetMonitorCapsFailure = true;
        return true;
    }
    if (_wcsicmp(mfgCode.c_str(), L"DEL") == 0) {
        out.manufacturerCode = L"DEL";
        out.modelPrefix = model;
        out.notes = L"Verified Dell MCCS: standard DDC/CI input, contrast, and RGB gain supported when DDC/CI is enabled in OSD.";
        return true;
    }
    if (_wcsicmp(mfgCode.c_str(), L"GSM") == 0) {
        out.manufacturerCode = L"GSM";
        out.modelPrefix = model;
        out.notes = L"Verified LG MCCS: supports brightness/contrast/input; some models require physical power wake after VCP 0xD6 Off.";
        return true;
    }
    return false;
}

std::wstring LookupMonitorDbValueLabel(const std::wstring& mfgCode, uint8_t vcpCode, uint32_t value) {
    // Verified AOC 0xDC Display/Gaming Mode labels (seen on AOC Q27G42ZE MCCS 2.2)
    if (_wcsicmp(mfgCode.c_str(), L"AOC") == 0 && vcpCode == vcp::kDisplayMode) {
        switch (value) {
            case 0x80: return L"Standard (0x80)";
            case 0x81: return L"Text / Reading (0x81)";
            case 0x82: return L"Internet (0x82)";
            case 0x83: return L"Game (0x83)";
            case 0x84: return L"Movie (0x84)";
            case 0x85: return L"Sports (0x85)";
            case 0x86: return L"Reading (0x86)";
            case 0x87: return L"FPS Gaming (0x87)";
            case 0x88: return L"RTS Gaming (0x88)";
            case 0x89: return L"Racing Gaming (0x89)";
            case 0x8A: return L"Gamer 1 (0x8A)";
            case 0x8B: return L"Gamer 2 (0x8B)";
            case 0x8C: return L"Gamer 3 (0x8C)";
            default: break;
        }
    }
    return {};
}

} // namespace bm
