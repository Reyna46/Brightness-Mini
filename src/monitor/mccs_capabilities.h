#pragma once

#include "core/types.h"
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace bm {

// Standard MCCS 2.2A VCP feature codes used by the Capability Discovery Engine & Virtual Remote
namespace vcp {
constexpr uint8_t kFactoryReset        = 0x04;
constexpr uint8_t kRestoreLuminance    = 0x05;
constexpr uint8_t kRestoreColor        = 0x08;
constexpr uint8_t kBrightness          = 0x10;
constexpr uint8_t kContrast            = 0x12;
constexpr uint8_t kColorTempPreset     = 0x14;
constexpr uint8_t kRedGain             = 0x16;
constexpr uint8_t kGreenGain           = 0x18;
constexpr uint8_t kBlueGain            = 0x1A;
constexpr uint8_t kInputSource         = 0x60;
constexpr uint8_t kSpeakerVolume       = 0x62;
constexpr uint8_t kAudioSource         = 0x63;
constexpr uint8_t kBacklight           = 0x6B;
constexpr uint8_t kRedBlackLevel       = 0x6C;
constexpr uint8_t kGreenBlackLevel     = 0x6E;
constexpr uint8_t kBlueBlackLevel      = 0x70;
constexpr uint8_t kGamma               = 0x72;
constexpr uint8_t kDisplayScaling      = 0x86;
constexpr uint8_t kSharpness           = 0x87;
constexpr uint8_t kSaturation          = 0x8A;
constexpr uint8_t kAudioMute           = 0x8D;
constexpr uint8_t kHue                 = 0x90;
constexpr uint8_t kFirmwareVersion     = 0xC9;
constexpr uint8_t kOsdControl          = 0xCA;
constexpr uint8_t kOsdLanguage         = 0xCC;
constexpr uint8_t kPowerMode           = 0xD6;
constexpr uint8_t kDisplayMode         = 0xDC;
constexpr uint8_t kVcpVersion          = 0xDF;
} // namespace vcp

struct VcpDescriptor {
    uint8_t        code;
    const wchar_t* name;
    VcpCategory    category;
    bool           isContinuous;
    bool           isReadOnly;
    bool           isWriteOnly;
};

// Lookup metadata for a known standard MCCS 2.2A VCP code (nullptr if unknown/vendor).
const VcpDescriptor* FindStandardVcpDescriptor(uint8_t code) noexcept;

// All standard VCP descriptors supported by the Virtual Remote Control.
const std::vector<VcpDescriptor>& StandardVcpCatalog();

// Resilient MCCS capabilities string parser (handles malformed strings, typos like HP's
// "port(monitor)", and >2-hex-digit vendor tokens like AOC's "E2A006(...)").
bool ParseMccsCapabilitiesString(std::string_view raw, MonitorCapabilitySet& out);

// Populate feature names & categories on cached capability entries after loading from disk.
void HydrateCapabilityMetadata(MonitorCapabilitySet& caps);

// Human-readable discrete value labels (HDMI 1/2, DisplayPort, USB-C, Color Temps, Power Modes, OSD Languages, etc.).
std::wstring FormatVcpDiscreteValue(uint8_t code, uint32_t value, const std::wstring& mfgCode = L"");

// Format human-readable category label.
const wchar_t* VcpCategoryLabel(VcpCategory cat) noexcept;

// Generate a complete human-readable diagnostic report for export.
std::string GenerateCapabilityReport(const MonitorInfo& mon, const MonitorCapabilitySet& caps);

} // namespace bm
