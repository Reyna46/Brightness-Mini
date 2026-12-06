#include "monitor/mccs_capabilities.h"
#include "monitor/monitor_db.h"

#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cstdio>

namespace bm {

namespace {

int HexDigit(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool ParseHexUint(std::string_view s, uint32_t& out) noexcept {
    if (s.empty() || s.size() > 8) return false;
    uint32_t v = 0;
    for (char c : s) {
        const int d = HexDigit(c);
        if (d < 0) return false;
        v = (v << 4) | static_cast<uint32_t>(d);
    }
    out = v;
    return true;
}

std::wstring AsciiToWide(std::string_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c >= 0x20 && c < 0x7F) out.push_back(static_cast<wchar_t>(c));
    }
    return out;
}

std::string WideToUtf8Simple(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

// Find matching ')' for an opening '(' at index openPos, handling arbitrary nesting safely.
size_t FindMatchingParen(std::string_view s, size_t openPos) noexcept {
    int depth = 0;
    for (size_t i = openPos; i < s.size(); ++i) {
        if (s[i] == '(') ++depth;
        else if (s[i] == ')') {
            --depth;
            if (depth == 0) return i;
        }
    }
    return s.size(); // Tolerate truncated capability strings cleanly
}

// Case-insensitive search for "key(" in raw string, returning inner slice between '(' and matching ')'.
bool ExtractSection(std::string_view raw, std::string_view key, std::string_view& outInner) {
    for (size_t i = 0; i + key.size() < raw.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < key.size(); ++j) {
            if (std::tolower(static_cast<unsigned char>(raw[i + j])) !=
                std::tolower(static_cast<unsigned char>(key[j]))) {
                match = false;
                break;
            }
        }
        if (match && raw[i + key.size()] == '(') {
            // Ensure preceding char isn't alphanumeric (so "vcp(" doesn't match "avcp(")
            if (i > 0 && std::isalnum(static_cast<unsigned char>(raw[i - 1]))) {
                continue;
            }
            const size_t openPos = i + key.size();
            const size_t closePos = FindMatchingParen(raw, openPos);
            outInner = raw.substr(openPos + 1, closePos - openPos - 1);
            return true;
        }
    }
    return false;
}

} // namespace

const std::vector<VcpDescriptor>& StandardVcpCatalog() {
    static const std::vector<VcpDescriptor> kCatalog = {
        { vcp::kBrightness,       L"Brightness",               VcpCategory::Image,  true,  false, false },
        { vcp::kBacklight,        L"Backlight",                VcpCategory::Image,  true,  false, false },
        { vcp::kContrast,         L"Contrast",                 VcpCategory::Image,  true,  false, false },
        { vcp::kSharpness,        L"Sharpness",                VcpCategory::Image,  true,  false, false },
        { vcp::kSaturation,       L"Saturation",               VcpCategory::Image,  true,  false, false },
        { vcp::kHue,              L"Hue",                      VcpCategory::Image,  true,  false, false },
        { vcp::kGamma,            L"Gamma",                    VcpCategory::Image,  false, false, false },
        { vcp::kDisplayScaling,   L"Display Scaling / Aspect", VcpCategory::Image,  false, false, false },
        { vcp::kColorTempPreset,  L"Color Temperature",        VcpCategory::Color,  false, false, false },
        { vcp::kRedGain,          L"Red Gain",                 VcpCategory::Color,  true,  false, false },
        { vcp::kGreenGain,        L"Green Gain",               VcpCategory::Color,  true,  false, false },
        { vcp::kBlueGain,         L"Blue Gain",                VcpCategory::Color,  true,  false, false },
        { vcp::kRedBlackLevel,    L"Red Offset / Black Level", VcpCategory::Color,  true,  false, false },
        { vcp::kGreenBlackLevel,  L"Green Offset / Black",     VcpCategory::Color,  true,  false, false },
        { vcp::kBlueBlackLevel,   L"Blue Offset / Black",      VcpCategory::Color,  true,  false, false },
        { vcp::kDisplayMode,      L"Picture / Gaming Mode",    VcpCategory::Gaming, false, false, false },
        { vcp::kSpeakerVolume,    L"Speaker Volume",           VcpCategory::Audio,  true,  false, false },
        { vcp::kAudioMute,        L"Audio Mute",               VcpCategory::Audio,  false, false, false },
        { vcp::kAudioSource,      L"Audio Source",             VcpCategory::Audio,  false, false, false },
        { vcp::kInputSource,      L"Input Source",             VcpCategory::Input,  false, false, false },
        { vcp::kPowerMode,        L"Monitor Power Mode",       VcpCategory::Power,  false, false, false },
        { vcp::kOsdLanguage,      L"OSD Language",             VcpCategory::Osd,    false, false, false },
        { vcp::kOsdControl,       L"OSD Lock / Control",       VcpCategory::Osd,    false, false, false },
        { vcp::kFirmwareVersion,  L"Firmware Version",         VcpCategory::System, false, true,  false },
        { vcp::kVcpVersion,       L"MCCS / VCP Version",       VcpCategory::System, false, true,  false },
        { vcp::kRestoreLuminance, L"Restore Bright/Contrast",  VcpCategory::System, false, false, true  },
        { vcp::kRestoreColor,     L"Restore Color Defaults",   VcpCategory::System, false, false, true  },
        { vcp::kFactoryReset,     L"Factory Reset",            VcpCategory::System, false, false, true  }
    };
    return kCatalog;
}

const VcpDescriptor* FindStandardVcpDescriptor(uint8_t code) noexcept {
    for (const auto& d : StandardVcpCatalog()) {
        if (d.code == code) return &d;
    }
    return nullptr;
}

const wchar_t* VcpCategoryLabel(VcpCategory cat) noexcept {
    switch (cat) {
        case VcpCategory::Image:  return L"Image";
        case VcpCategory::Color:  return L"Color";
        case VcpCategory::Gaming: return L"Picture / Gaming";
        case VcpCategory::Audio:  return L"Audio";
        case VcpCategory::Input:  return L"Input";
        case VcpCategory::Power:  return L"Power";
        case VcpCategory::Osd:    return L"OSD";
        case VcpCategory::System: return L"System";
        default:                  return L"Other";
    }
}

bool ParseMccsCapabilitiesString(std::string_view raw, MonitorCapabilitySet& out) {
    out.rawCapsString.assign(raw.data(), raw.size());
    out.features.clear();
    out.skippedVendorTokens.clear();

    if (raw.empty()) return false;

    std::string_view modelInner;
    if (ExtractSection(raw, "model", modelInner)) {
        out.modelFromCaps = AsciiToWide(modelInner);
    }

    std::string_view verInner;
    if (ExtractSection(raw, "mccs_ver", verInner)) {
        out.mccsVersion = AsciiToWide(verInner);
    }

    std::string_view vcpInner;
    if (!ExtractSection(raw, "vcp", vcpInner)) {
        return false;
    }

    // Parse tokens inside vcp(...): supports standard 2-hex codes with optional (v1 v2 ...)
    // AND safely skips/records extended vendor tokens (e.g., AOC's E2A006(00 01 02)).
    size_t i = 0;
    const size_t n = vcpInner.size();
    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(vcpInner[i]))) ++i;
        if (i >= n) break;

        if (vcpInner[i] == '(') {
            // Unexpected stray paren group -> skip cleanly
            const size_t closePos = FindMatchingParen(vcpInner, i);
            i = (closePos < n) ? (closePos + 1) : n;
            continue;
        }

        const size_t tokStart = i;
        while (i < n && !std::isspace(static_cast<unsigned char>(vcpInner[i])) &&
               vcpInner[i] != '(' && vcpInner[i] != ')') {
            ++i;
        }
        const std::string_view tok = vcpInner.substr(tokStart, i - tokStart);

        // Optional allowed values list immediately following token (or separated by space before '(')
        std::vector<uint32_t> vals;
        size_t lookahead = i;
        while (lookahead < n && std::isspace(static_cast<unsigned char>(vcpInner[lookahead]))) ++lookahead;
        if (lookahead < n && vcpInner[lookahead] == '(') {
            const size_t closePos = FindMatchingParen(vcpInner, lookahead);
            const std::string_view listSlice = vcpInner.substr(lookahead + 1, closePos - lookahead - 1);
            size_t p = 0;
            while (p < listSlice.size()) {
                while (p < listSlice.size() && std::isspace(static_cast<unsigned char>(listSlice[p]))) ++p;
                const size_t vs = p;
                while (p < listSlice.size() && !std::isspace(static_cast<unsigned char>(listSlice[p]))) ++p;
                if (p > vs) {
                    uint32_t v = 0;
                    if (ParseHexUint(listSlice.substr(vs, p - vs), v)) {
                        vals.push_back(v);
                    }
                }
            }
            i = (closePos < n) ? (closePos + 1) : n;
        }

        uint32_t codeVal = 0;
        if (tok.size() == 2 && ParseHexUint(tok, codeVal)) {
            const uint8_t code = static_cast<uint8_t>(codeVal);
            if (const auto* desc = FindStandardVcpDescriptor(code)) {
                // Avoid duplicates
                if (!out.FindFeature(code)) {
                    VcpFeatureInfo fi{};
                    fi.code = code;
                    fi.name = desc->name;
                    fi.category = desc->category;
                    fi.isContinuous = desc->isContinuous && vals.empty();
                    fi.isWriteOnly = desc->isWriteOnly;
                    fi.inCapsString = true;
                    fi.status = desc->isReadOnly
                        ? VcpCapabilityStatus::ReadOnly
                        : (desc->isWriteOnly ? VcpCapabilityStatus::Writable : VcpCapabilityStatus::Unverified);
                    fi.allowedValues = std::move(vals);
                    out.features.push_back(std::move(fi));
                }
            } else if (code >= 0xE0) {
                out.skippedVendorTokens.emplace_back(tok.data(), tok.size());
            }
        } else if (!tok.empty()) {
            // Extended vendor token (e.g., E2A006, F8E111) — safely recorded, never blindly written!
            out.skippedVendorTokens.emplace_back(tok.data(), tok.size());
        }
    }

    return !out.features.empty() || !out.modelFromCaps.empty() || !out.mccsVersion.empty();
}

void HydrateCapabilityMetadata(MonitorCapabilitySet& caps) {
    for (auto& f : caps.features) {
        if (const auto* desc = FindStandardVcpDescriptor(f.code)) {
            f.name = desc->name;
            f.category = desc->category;
        } else if (f.name.empty()) {
            wchar_t buf[24]{};
            wsprintfW(buf, L"VCP 0x%02X", f.code);
            f.name = buf;
        }
    }
}

std::wstring FormatVcpDiscreteValue(uint8_t code, uint32_t value, const std::wstring& mfgCode) {
    // Check verified manufacturer compatibility DB overrides first
    if (!mfgCode.empty()) {
        std::wstring dbLabel = LookupMonitorDbValueLabel(mfgCode, code, value);
        if (!dbLabel.empty()) return dbLabel;
    }

    wchar_t hexBuf[64]{};
    switch (code) {
        case vcp::kInputSource:
            switch (value) {
                case 0x01: return L"VGA 1 (0x01)";
                case 0x02: return L"VGA 2 (0x02)";
                case 0x03: return L"DVI 1 (0x03)";
                case 0x04: return L"DVI 2 (0x04)";
                case 0x0F: return L"DisplayPort 1 (0x0F)";
                case 0x10: return L"DisplayPort 2 (0x10)";
                case 0x11: return L"HDMI 1 (0x11)";
                case 0x12: return L"HDMI 2 (0x12)";
                case 0x13: return L"HDMI 3 (0x13)";
                case 0x1B: return L"USB-C (0x1B)";
                default:
                    wsprintfW(hexBuf, L"Input 0x%02X", value);
                    return hexBuf;
            }
        case vcp::kColorTempPreset:
            switch (value) {
                case 0x01: return L"sRGB";
                case 0x02: return L"Display Native";
                case 0x03: return L"4000K (Warm)";
                case 0x04: return L"5000K (Warm)";
                case 0x05: return L"6500K (Standard)";
                case 0x06: return L"7500K (Cool)";
                case 0x07: return L"8200K";
                case 0x08: return L"9300K (Cool)";
                case 0x09: return L"10000K";
                case 0x0A: return L"11500K";
                case 0x0B: return L"User 1 (Custom RGB)";
                case 0x0C: return L"User 2";
                case 0x0D: return L"User 3";
                default:
                    wsprintfW(hexBuf, L"Preset 0x%02X", value);
                    return hexBuf;
            }
        case vcp::kPowerMode:
            switch (value) {
                case 0x01: return L"On (0x01)";
                case 0x02: return L"Standby (0x02)";
                case 0x03: return L"Suspend (0x03)";
                case 0x04: return L"DPM Off / Standby (0x04)";
                case 0x05: return L"Hardware Power Off (0x05)";
                default:
                    wsprintfW(hexBuf, L"Power 0x%02X", value);
                    return hexBuf;
            }
        case vcp::kAudioMute:
            switch (value) {
                case 0x01: return L"Muted (0x01)";
                case 0x02: return L"Unmuted (0x02)";
                default:
                    wsprintfW(hexBuf, L"Mute 0x%02X", value);
                    return hexBuf;
            }
        case vcp::kDisplayScaling:
            switch (value) {
                case 0x01: return L"None / Native";
                case 0x02: return L"Max Image (Keep Aspect)";
                case 0x03: return L"Max Vertical";
                case 0x04: return L"Max Horizontal";
                case 0x05: return L"Stretch Full";
                default:
                    wsprintfW(hexBuf, L"Scaling 0x%02X", value);
                    return hexBuf;
            }
        case vcp::kDisplayMode:
            switch (value) {
                case 0x00: return L"Standard / Default";
                case 0x01: return L"Productivity";
                case 0x02: return L"Mixed";
                case 0x03: return L"Movie";
                case 0x04: return L"User";
                case 0x05: return L"Games";
                case 0x06: return L"Sports";
                case 0x07: return L"Professional";
                case 0x08: return L"Standard (Intermediate)";
                case 0x09: return L"Dynamic Contrast";
                default:
                    wsprintfW(hexBuf, L"Mode 0x%02X", value);
                    return hexBuf;
            }
        case vcp::kOsdControl:
            switch (value) {
                case 0x01: return L"OSD Disabled / Locked";
                case 0x02: return L"OSD Enabled / Unlocked";
                default:
                    wsprintfW(hexBuf, L"OSD 0x%02X", value);
                    return hexBuf;
            }
        case vcp::kOsdLanguage:
            switch (value) {
                case 0x01: return L"Chinese (Traditional)";
                case 0x02: return L"English";
                case 0x03: return L"French";
                case 0x04: return L"German";
                case 0x05: return L"Italian";
                case 0x06: return L"Japanese";
                case 0x07: return L"Korean";
                case 0x08: return L"Portuguese";
                case 0x09: return L"Russian";
                case 0x0A: return L"Spanish";
                case 0x0B: return L"Swedish";
                case 0x0C: return L"Turkish";
                case 0x0D: return L"Chinese (Simplified)";
                case 0x12: return L"Polish";
                case 0x14: return L"Dutch";
                case 0x16: return L"Czech";
                case 0x1E: return L"Arabic";
                default:
                    wsprintfW(hexBuf, L"Lang 0x%02X", value);
                    return hexBuf;
            }
        default:
            wsprintfW(hexBuf, L"%u (0x%02X)", value, value);
            return hexBuf;
    }
}

std::string GenerateCapabilityReport(const MonitorInfo& mon, const MonitorCapabilitySet& caps) {
    std::string out;
    out.reserve(4096);
    char line[256]{};

    out += "# Brightness Mini — Monitor Diagnostic Capability Report\r\n\r\n";
    out += "## Hardware Identification\r\n";
    out += "- Display Name: " + WideToUtf8Simple(mon.DisplayTitle()) + "\r\n";
    out += "- EDID Model: " + WideToUtf8Simple(mon.edid.modelName.empty() ? mon.friendlyName : mon.edid.modelName) + "\r\n";
    out += "- Manufacturer: " + WideToUtf8Simple(mon.edid.manufacturerName) + " (" + WideToUtf8Simple(mon.edid.manufacturerCode) + ")\r\n";
    out += "- Serial Number: " + WideToUtf8Simple(mon.edid.serialNumber.empty() ? L"N/A" : mon.edid.serialNumber) + "\r\n";
    out += "- Hardware ID: " + WideToUtf8Simple(mon.edid.hardwareId.empty() ? mon.id : mon.edid.hardwareId) + "\r\n";
    if (mon.edid.valid) {
        wsprintfA(line, "- Manufacture Date: Week %u, %u\r\n", mon.edid.mfgWeek, mon.edid.mfgYear);
        out += line;
        if (mon.edid.nativeWidth > 0) {
            wsprintfA(line, "- Native Resolution (EDID): %ux%u\r\n", mon.edid.nativeWidth, mon.edid.nativeHeight);
            out += line;
        }
    }
    out += "- GDI Device: " + WideToUtf8Simple(mon.deviceName) + "\r\n";
    out += "- Connection Type: " + WideToUtf8Simple(mon.connectionType.empty() ? L"Unknown" : mon.connectionType) + "\r\n";
    out += "- Control Backend: " + WideToUtf8Simple(ControlMethodLabel(mon.method)) + "\r\n";
    out += "- MCCS Version: " + WideToUtf8Simple(caps.mccsVersion.empty() ? L"Unknown" : caps.mccsVersion) + "\r\n";
    out += "- Firmware Version: " + WideToUtf8Simple(caps.firmwareVersion.empty() ? L"N/A" : caps.firmwareVersion) + "\r\n";
    out += "- Source: " + std::string(caps.fromCache ? "Cached" : "Live DDC/CI Probe") + "\r\n\r\n";

    out += "## Verified MCCS/VCP Features\r\n";
    out += "| VCP | Feature | Category | Status | Type | Current | Max | Allowed Values |\r\n";
    out += "|---|---|---|---|---|---:|---:|---|\r\n";
    for (const auto& f : caps.features) {
        wsprintfA(line, "| 0x%02X | %s | %s | %s | %s | %u | %u | ",
                  f.code,
                  WideToUtf8Simple(f.name).c_str(),
                  WideToUtf8Simple(VcpCategoryLabel(f.category)).c_str(),
                  WideToUtf8Simple(VcpStatusLabel(f.status)).c_str(),
                  f.isWriteOnly ? "Write-Only" : (f.isContinuous ? "Continuous" : "Discrete"),
                  f.currentValue,
                  f.maxValue);
        out += line;
        if (f.allowedValues.empty()) {
            out += "-";
        } else {
            for (size_t i = 0; i < f.allowedValues.size(); ++i) {
                char hb[16]{};
                wsprintfA(hb, i == 0 ? "0x%02X" : ", 0x%02X", f.allowedValues[i]);
                out += hb;
            }
        }
        out += " |\r\n";
    }

    if (!caps.skippedVendorTokens.empty()) {
        out += "\r\n## Skipped Vendor / Extended Tokens (Not Probed for Safety)\r\n";
        for (size_t i = 0; i < caps.skippedVendorTokens.size(); ++i) {
            if (i > 0) out += ", ";
            out += caps.skippedVendorTokens[i];
        }
        out += "\r\n";
    }

    if (!caps.rawCapsString.empty()) {
        out += "\r\n## Raw MCCS Capabilities String\r\n```\r\n";
        out += caps.rawCapsString;
        out += "\r\n```\r\n";
    }

    return out;
}

} // namespace bm
