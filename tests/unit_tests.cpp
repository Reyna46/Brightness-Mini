#include "core/brightness_math.h"
#include "core/coalescer.h"
#include "core/config.h"
#include "core/single_instance.h"
#include "monitor/color_temp_engine.h"
#include "monitor/display_enum.h"
#include "monitor/dxva_backend.h"
#include "monitor/edid_parser.h"
#include "monitor/mccs_capabilities.h"
#include "monitor/monitor_db.h"
#include "monitor/windows_display_control.h"
#include "monitor/wmi_backend.h"
#include "ui/hotkeys.h"

#include <commctrl.h>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace {

int gPassed = 0;
int gFailed = 0;

void Check(bool cond, const char* expr, int line) {
    if (cond) {
        ++gPassed;
    } else {
        ++gFailed;
        std::printf("[FAIL] line %d: %s\n", line, expr);
    }
}

#define EXPECT_TRUE(x) Check((x), #x, __LINE__)
#define EXPECT_EQ(a, b) Check(((a) == (b)), #a " == " #b, __LINE__)

void TestBrightnessMathAndScheduling() {
    EXPECT_EQ(bm::NormalizedToRaw(0, 0, 100), 0U);
    EXPECT_EQ(bm::NormalizedToRaw(50, 0, 100), 50U);
    EXPECT_EQ(bm::NormalizedToRaw(100, 0, 100), 100U);
    EXPECT_EQ(bm::NormalizedToRaw(-20, 0, 100), 0U);
    EXPECT_EQ(bm::NormalizedToRaw(150, 0, 100), 100U);
    EXPECT_EQ(bm::NormalizedToRaw(0, 10, 90), 10U);
    EXPECT_EQ(bm::NormalizedToRaw(50, 10, 90), 50U);
    EXPECT_EQ(bm::NormalizedToRaw(100, 10, 90), 90U);
    EXPECT_EQ(bm::NormalizedToRaw(50, 0, 255), 128U);

    EXPECT_EQ(bm::RawToNormalized(10, 10, 90), 0);
    EXPECT_EQ(bm::RawToNormalized(50, 10, 90), 50);
    EXPECT_EQ(bm::RawToNormalized(90, 10, 90), 100);
    EXPECT_EQ(bm::RawToNormalized(128, 0, 255), 50);
    EXPECT_EQ(bm::RawToNormalized(50, 50, 50), 100);

    // Per-monitor min/max brightness limits
    EXPECT_EQ(bm::ApplyBrightnessLimits(5, 15, 85), 15);
    EXPECT_EQ(bm::ApplyBrightnessLimits(95, 15, 85), 85);
    EXPECT_EQ(bm::ApplyBrightnessLimits(50, 15, 85), 50);
    EXPECT_EQ(bm::ApplyBrightnessLimits(50, 70, 30), 70); // max < min safely clamped

    // WMI discrete level snapping
    std::vector<uint8_t> wmiLevels{ 0, 10, 25, 50, 75, 100 };
    EXPECT_EQ(bm::SnapToWmiLevel(12, wmiLevels), 10);
    EXPECT_EQ(bm::SnapToWmiLevel(22, wmiLevels), 25);
    EXPECT_EQ(bm::SnapToWmiLevel(88, wmiLevels), 100);

    // Overlay alpha safety cap
    EXPECT_EQ(bm::ComputeOverlayAlpha(false, 50, 0), 0);
    EXPECT_EQ(bm::ComputeOverlayAlpha(false, 0, 80), bm::kMaxOverlayAlpha);
    EXPECT_EQ(bm::ComputeOverlayAlpha(true, 0, 0), bm::kMaxOverlayAlpha);

    // Clock scheduling math (same-day and wrap-across-midnight)
    EXPECT_EQ(bm::ComputeMsUntilClockTime(10, 0, 0, 11, 30), 5400000ULL);
    EXPECT_EQ(bm::ComputeMsUntilClockTime(23, 30, 0, 0, 30), 3600000ULL);
    EXPECT_EQ(bm::ComputeMsUntilClockTime(12, 0, 0, 12, 0), 86400000ULL);

    // Adaptive inactivity remaining time math
    EXPECT_EQ(bm::ComputeRemainingInactivityMs(600000ULL, 120000ULL), 480000ULL);
    EXPECT_EQ(bm::ComputeRemainingInactivityMs(600000ULL, 650000ULL), 0ULL);

    // f.lux Kelvin -> RGB perceptual blackbody curve & sunset/sunrise schedule
    float r = 0, g = 0, b = 0;
    bm::KelvinToRgbMultipliers(6500, r, g, b);
    EXPECT_TRUE(r > 0.99f && g > 0.99f && b > 0.99f);
    bm::KelvinToRgbMultipliers(3400, r, g, b);
    EXPECT_TRUE(r > 0.99f && g > 0.65f && g < 0.85f && b < 0.65f);
    bm::KelvinToRgbMultipliers(1900, r, g, b);
    EXPECT_TRUE(r > 0.99f && g < 0.60f && b >= 0.11f && b < 0.25f);
    EXPECT_TRUE(bm::IsInNightSchedule(22, 30, 20, 0, 7, 0));
    EXPECT_TRUE(bm::IsInNightSchedule(3, 15, 20, 0, 7, 0));
    EXPECT_TRUE(!bm::IsInNightSchedule(14, 0, 20, 0, 7, 0));
}

void TestCoalescer() {
    bm::BrightnessCoalescer c(25);
    EXPECT_TRUE(c.Empty());

    // Coalesce rapid brightness + separate VCP code independently
    c.Enqueue(L"MON_A", 40, 1000, false);
    c.Enqueue(L"MON_A", 70, 1010, false);
    c.EnqueueVcp(L"MON_A", bm::vcp::kContrast, 55, 1005, false);
    c.EnqueueVcp(L"MON_A", bm::vcp::kContrast, 62, 1012, false);
    EXPECT_EQ(c.Size(), 2U);

    auto ready = c.PopReady(1035);
    EXPECT_EQ(ready.size(), 2U);
    EXPECT_EQ(ready[0].targetBrightness(), 70);
    EXPECT_EQ(ready[1].vcpCode, bm::vcp::kContrast);
    EXPECT_EQ(ready[1].targetValue, 62U);

    // Hard bound <= 128
    c.Clear();
    for (int i = 0; i < 300; ++i) {
        c.EnqueueVcp(L"MON_" + std::to_wstring(i), 0x10, static_cast<uint32_t>(i % 101), 3000, false);
    }
    EXPECT_TRUE(c.Size() <= 128U);
}

void TestEdidParser() {
    // Construct valid synthetic 128-byte EDID for "AOC", product 0xB458, week 12 / 2024, 2560x1440, model & serial
    uint8_t edid[128]{};
    const uint8_t hdr[8] = { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
    std::memcpy(edid, hdr, 8);
    // "AOC": A=1, O=15, C=3 -> (1<<10)|(15<<5)|3 = 0x05E3
    edid[8] = 0x05;
    edid[9] = 0xE3;
    edid[10] = 0x58;
    edid[11] = 0xB4;
    edid[16] = 12;   // week 12
    edid[17] = 34;   // 1990 + 34 = 2024

    // Detailed Timing Descriptor at 54: 2560 (0xA00) x 1440 (0x5A0)
    edid[54] = 0x01; edid[55] = 0x50; // non-zero pixel clock
    edid[56] = 0x00;                  // H active low = 0x00
    edid[58] = 0xA0;                  // H active high nibble = 0xA -> 0xA00 = 2560
    edid[59] = 0xA0;                  // V active low = 0xA0
    edid[61] = 0x50;                  // V active high nibble = 0x5 -> 0x5A0 = 1440

    // Monitor Name descriptor (0xFC) at 72
    edid[75] = 0xFC;
    std::memcpy(edid + 77, "Q27G42ZE\x0A    ", 13);
    // Serial descriptor (0xFF) at 90
    edid[93] = 0xFF;
    std::memcpy(edid + 95, "SN12345678\x0A  ", 13);

    bm::EdidInfo info;
    EXPECT_TRUE(bm::ParseEdidBlock(edid, sizeof(edid), info));
    EXPECT_EQ(info.manufacturerCode, L"AOC");
    EXPECT_EQ(info.manufacturerName, L"AOC");
    EXPECT_EQ(info.productCode, 0xB458);
    EXPECT_EQ(info.mfgWeek, 12);
    EXPECT_EQ(info.mfgYear, 2024);
    EXPECT_EQ(info.nativeWidth, 2560U);
    EXPECT_EQ(info.nativeHeight, 1440U);
    EXPECT_EQ(info.modelName, L"Q27G42ZE");
    EXPECT_EQ(info.serialNumber, L"SN12345678");
    EXPECT_TRUE(info.edidHash != 0ULL);

    // Reject truncated/invalid EDID cleanly
    uint8_t bad[64]{};
    bm::EdidInfo badInfo;
    EXPECT_TRUE(!bm::ParseEdidBlock(bad, sizeof(bad), badInfo));
}

void TestMccsCapabilitiesParser() {
    // 1. Real AOC Q27G42ZE capabilities string (with 6-hex vendor tokens E2A006 / F8E111!)
    const char* aocCaps =
        "(prot(monitor)type(LCD)model(Q27G42ZE)cmds(01 02 03 07 0C E3 F3)"
        "vcp(04 10 12 14(01 05 06 08 0B) 16 18 1A 60(0F 11 12) 62 86(01 02) 87 8D(01 02) CC(02 03) D6(01 04 05) DC(80 83 87) DF "
        "E2A006(00 01 02 03) F8E111(00 01 02) FD FF)mswhql(1)mccs_ver(2.2))";
    bm::MonitorCapabilitySet aoc;
    EXPECT_TRUE(bm::ParseMccsCapabilitiesString(aocCaps, aoc));
    EXPECT_EQ(aoc.modelFromCaps, L"Q27G42ZE");
    EXPECT_EQ(aoc.mccsVersion, L"2.2");
    EXPECT_TRUE(aoc.FindFeature(bm::vcp::kBrightness) != nullptr);
    EXPECT_TRUE(aoc.FindFeature(bm::vcp::kSpeakerVolume) != nullptr);
    EXPECT_TRUE(aoc.FindFeature(bm::vcp::kSharpness) != nullptr);
    EXPECT_TRUE(aoc.FindFeature(bm::vcp::kDisplayMode) != nullptr);
    EXPECT_TRUE(!aoc.skippedVendorTokens.empty()); // E2A006, F8E111 safely recorded & skipped!
    if (const auto* inp = aoc.FindFeature(bm::vcp::kInputSource)) {
        EXPECT_EQ(inp->allowedValues.size(), 3U);
        EXPECT_EQ(inp->allowedValues[0], 0x0FU);
        EXPECT_EQ(inp->allowedValues[1], 0x11U);
        EXPECT_EQ(inp->allowedValues[2], 0x12U);
    }

    // 2. Real HP LA2205wg capabilities string (with "port(monitor)" typo & RGB black levels, no audio)
    const char* hpCaps =
        "(port(monitor)type(lcd)model(HP Compaq LA2205wg)vcp(04 10 12 14(01 05 08 0B) 16 18 1A 60(01 03 0F) 6C 6E 70 C9 D6(01 04 05) DF)mccs_ver(2.2))";
    bm::MonitorCapabilitySet hp;
    EXPECT_TRUE(bm::ParseMccsCapabilitiesString(hpCaps, hp));
    EXPECT_EQ(hp.modelFromCaps, L"HP Compaq LA2205wg");
    EXPECT_TRUE(hp.FindFeature(bm::vcp::kRedBlackLevel) != nullptr);
    EXPECT_TRUE(hp.FindFeature(bm::vcp::kSpeakerVolume) == nullptr);
    EXPECT_TRUE(hp.FindFeature(bm::vcp::kSharpness) == nullptr);

    // 3. Malformed/truncated capabilities string handled safely without crash
    bm::MonitorCapabilitySet broken;
    EXPECT_TRUE(bm::ParseMccsCapabilitiesString("(vcp(10 12 60(0F 11", broken));
    EXPECT_TRUE(broken.FindFeature(bm::vcp::kBrightness) != nullptr);
    EXPECT_TRUE(broken.FindFeature(bm::vcp::kInputSource) != nullptr);

    // 4. Discrete label formatting + Monitor DB override
    EXPECT_EQ(bm::FormatVcpDiscreteValue(bm::vcp::kInputSource, 0x0F), L"DisplayPort 1 (0x0F)");
    EXPECT_EQ(bm::FormatVcpDiscreteValue(bm::vcp::kInputSource, 0x1B), L"USB-C (0x1B)");
    EXPECT_EQ(bm::FormatVcpDiscreteValue(bm::vcp::kDisplayMode, 0x87, L"AOC"), L"FPS Gaming (0x87)");
}

void TestConfigProfilesAndHotkeys() {
    bm::AppConfig src;
    src.ecoMode = true;
    src.presets.night = 15;
    src.presets.reading = 42;
    src.presets.work = 62;
    src.presets.gaming = 88;
    src.presets.day = 95;
    src.power.inactivityOffMinutes = 15;
    src.power.pcWarningSeconds = 45;
    src.power.notifyBeforeAction = true;
    src.SetMonitorState(L"\\\\?\\DISPLAY#AOCB458#1", 73, 18);
    src.SetMonitorPrefs(L"\\\\?\\DISPLAY#AOCB458#1", false, L"Main 27\", Office", 10, 90, true, false);

    bm::MonitorProfile prof;
    prof.name = L"Movie Night";
    bm::ProfileMonitorEntry pe{};
    pe.monitorId = L"\\\\?\\DISPLAY#AOCB458#1";
    pe.brightness = 30;
    pe.hasContrast = true;
    pe.contrast = 65;
    pe.hasVolume = true;
    pe.volume = 40;
    prof.entries.push_back(pe);
    src.profiles.push_back(prof);

    const std::string ini = bm::SerializeConfig(src);
    bm::AppConfig dst;
    EXPECT_TRUE(bm::ParseConfigText(ini, dst));
    EXPECT_EQ(dst.ecoMode, true);
    EXPECT_EQ(dst.presets.reading, 42);
    EXPECT_EQ(dst.presets.gaming, 88);
    EXPECT_EQ(dst.power.inactivityOffMinutes, 15);
    EXPECT_EQ(dst.power.pcWarningSeconds, 45);
    if (const auto* m1 = dst.FindMonitorState(L"\\\\?\\DISPLAY#AOCB458#1")) {
        EXPECT_EQ(m1->minBrightness, 10);
        EXPECT_EQ(m1->maxBrightness, 90);
        EXPECT_EQ(m1->syncSelected, false);
        EXPECT_EQ(m1->customName, L"Main 27\", Office");
    } else {
        EXPECT_TRUE(false);
    }
    EXPECT_EQ(dst.profiles.size(), 1U);
    if (!dst.profiles.empty()) {
        EXPECT_EQ(dst.profiles[0].name, L"Movie Night");
        EXPECT_EQ(dst.profiles[0].entries[0].contrast, 65U);
        EXPECT_EQ(dst.profiles[0].entries[0].volume, 40U);
    }

    // Standalone profile export/import round-trip
    const std::string profText = bm::SerializeProfile(prof);
    bm::MonitorProfile parsedProf;
    EXPECT_TRUE(bm::ParseProfileText(profText, parsedProf));
    EXPECT_EQ(parsedProf.name, L"Movie Night");
    EXPECT_EQ(parsedProf.entries.size(), 1U);

    // Hotkey formatting
    EXPECT_EQ(bm::FormatHotkeyString(MOD_CONTROL | MOD_ALT, VK_UP), L"Ctrl+Alt+Up");
    EXPECT_EQ(bm::FormatHotkeyString(MOD_CONTROL | MOD_ALT, VK_BACK), L"Ctrl+Alt+Backspace");
}

void TestSingleInstance() {
    bm::SingleInstanceGuard g1;
    EXPECT_TRUE(g1.Acquire());
    bm::SingleInstanceGuard g2;
    EXPECT_TRUE(!g2.Acquire());
}

void ProbeLiveHardwareReadOnly() {
    std::printf("\n--- Live Hardware & Capability Discovery Probe (Read-Only) ---\n");
    const auto monitors = bm::EnumerateDisplayMonitors();
    std::printf("Detected active display(s): %zu\n", monitors.size());
    EXPECT_TRUE(!monitors.empty());

    bm::WmiBrightnessBackend wmi;
    std::vector<bm::WmiDisplayBrightness> wmiDisplays;
    const bool wmiOk = wmi.QueryDisplays(wmiDisplays);
    std::printf("WMI internal display query: %s (%zu instance(s))\n", wmiOk ? "supported" : "none/unavailable", wmiDisplays.size());
    wmi.Release();
    wmi.UninitializeThread();

    for (size_t i = 0; i < monitors.size(); ++i) {
        const auto& m = monitors[i];
        const auto disp = bm::QueryWindowsDisplaySettings(m.deviceName, m.hMonitor, m.hasDisplayConfigIds, m.adapterId, m.targetId);
        std::printf("  [%zu] %ls | Mfg=%ls (%ls) | Serial=%ls | MfgDate=W%u/%u | Conn=%ls | CurMode=%ux%u@%uHz | Modes=%zu | DPI=%u%% | HDR=%s\n",
                    i,
                    m.friendlyName.c_str(),
                    m.edid.manufacturerName.c_str(),
                    m.edid.manufacturerCode.c_str(),
                    m.edid.serialNumber.empty() ? L"N/A" : m.edid.serialNumber.c_str(),
                    m.edid.mfgWeek, m.edid.mfgYear,
                    m.connectionType.c_str(),
                    disp.currentWidth, disp.currentHeight, disp.currentRefreshHz,
                    disp.supportedModes.size(),
                    disp.dpiScalePercent,
                    disp.hdrSupported ? (disp.hdrEnabled ? "Supported(On)" : "Supported(Off)") : "Unsupported");

        bm::PhysicalMonitorGroup grp;
        if (grp.Open(m.hMonitor)) {
            bm::MonitorCapabilitySet caps;
            if (bm::DiscoverMonitorCapabilities(grp.PrimaryHandle(), m, caps)) {
                int writable = 0, ro = 0, unv = 0;
                for (const auto& f : caps.features) {
                    if (f.status == bm::VcpCapabilityStatus::Writable) ++writable;
                    else if (f.status == bm::VcpCapabilityStatus::ReadOnly) ++ro;
                    else ++unv;
                }
                std::printf("       MCCS=%ls | Firmware=%ls | Verified VCPs: %d writable, %d read-only, %d unverified | Skipped vendor tokens: %zu\n",
                            caps.mccsVersion.c_str(),
                            caps.firmwareVersion.empty() ? L"N/A" : caps.firmwareVersion.c_str(),
                            writable, ro, unv, caps.skippedVendorTokens.size());
                const std::string rep = bm::GenerateCapabilityReport(m, caps);
                EXPECT_TRUE(rep.size() > 200);
            }
            grp.Close();
        }
    }
}

} // namespace

int main() {
    TestBrightnessMathAndScheduling();
    TestCoalescer();
    TestEdidParser();
    TestMccsCapabilitiesParser();
    TestConfigProfilesAndHotkeys();
    TestSingleInstance();
    ProbeLiveHardwareReadOnly();

    std::printf("\nSummary: %d passed, %d failed\n", gPassed, gFailed);
    return (gFailed == 0) ? 0 : 1;
}
