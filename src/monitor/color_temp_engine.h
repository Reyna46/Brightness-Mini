#pragma once

#include "core/types.h"
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

namespace bm {

constexpr int kKelvinMin     = 1900; // Deep candlelight amber
constexpr int kKelvinDaylight = 6500; // Neutral daylight (identity ramp)

constexpr int ClampKelvin(int k) noexcept {
    return (k < kKelvinMin) ? kKelvinMin : ((k > kKelvinDaylight) ? kKelvinDaylight : k);
}

// Pure Tanner Helland perceptual blackbody Kelvin -> normalized RGB multipliers [0..1].
// At 6500K returns exact (1.0f, 1.0f, 1.0f).
void KelvinToRgbMultipliers(int kelvin, float& outR, float& outG, float& outB) noexcept;

// Pure schedule helper: returns true if current local time (curH:curM) falls in the night window
// between sunset (setH:setM) and sunrise (riseH:riseM). Handles overnight wrap cleanly.
constexpr bool IsInNightSchedule(int curH, int curM, int setH, int setM, int riseH, int riseM) noexcept {
    const int cur  = curH * 60 + curM;
    const int setT = setH * 60 + setM;
    const int rise = riseH * 60 + riseM;
    if (setT == rise) return false;
    if (setT > rise) {
        // Normal overnight window e.g. 20:00 -> 07:00
        return (cur >= setT || cur < rise);
    }
    // Same-day window e.g. 01:00 -> 06:00
    return (cur >= setT && cur < rise);
}

// Native Win32 hardware LUT (SetDeviceGammaRamp) f.lux-style color temperature engine.
// - Zero GPU usage, zero CPU usage, zero overlay windows, zero extra RAM.
// - Automatically captures and restores original display gamma ramps on off/recovery/exit.
class ColorTempEngine {
public:
    ColorTempEngine() = default;
    ~ColorTempEngine();

    ColorTempEngine(const ColorTempEngine&) = delete;
    ColorTempEngine& operator=(const ColorTempEngine&) = delete;

    // Apply color temperature (1900K..6500K) to active monitors.
    // When enabled == false or kelvin >= 6500, restores original hardware ramps.
    void Apply(const std::vector<MonitorInfo>& monitors, bool enabled, int kelvin);

    // Immediately restore original hardware gamma ramps on all touched displays.
    void RestoreAll() noexcept;

    bool IsWarmthActive() const noexcept { return active_ && currentKelvin_ < kKelvinDaylight; }
    int  CurrentKelvin() const noexcept { return active_ ? currentKelvin_ : kKelvinDaylight; }

private:
    struct GammaRamp {
        WORD r[256];
        WORD g[256];
        WORD b[256];
    };

    struct SavedDisplayRamp {
        std::wstring deviceName;
        GammaRamp    original{};
        bool         hasOriginal = false;
    };

    SavedDisplayRamp* EnsureSavedOriginal(const std::wstring& deviceName);
    static void BuildIdentityRamp(GammaRamp& out) noexcept;
    static void BuildScaledRamp(const GammaRamp& base, float rMul, float gMul, float bMul, GammaRamp& out) noexcept;

    std::vector<SavedDisplayRamp> saved_;
    bool active_ = false;
    int  currentKelvin_ = kKelvinDaylight;
};

} // namespace bm
