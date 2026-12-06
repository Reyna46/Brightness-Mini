#include "monitor/color_temp_engine.h"

#include <algorithm>
#include <cmath>

namespace bm {

void KelvinToRgbMultipliers(int kelvin, float& outR, float& outG, float& outB) noexcept {
    const int k = ClampKelvin(kelvin);
    if (k >= kKelvinDaylight) {
        outR = 1.0f;
        outG = 1.0f;
        outB = 1.0f;
        return;
    }

    // Tanner Helland blackbody approximation normalized so 6500K maps cleanly to (1, 1, 1)
    const double temp = static_cast<double>(k) / 100.0;
    const double r = 255.0;

    double g = 99.4708025861 * std::log(temp) - 161.1195681661;
    g = std::clamp(g, 0.0, 255.0);

    double b = 0.0;
    if (temp > 19.0) {
        b = 138.5177312231 * std::log(temp - 10.0) - 305.0447927307;
        b = std::clamp(b, 0.0, 255.0);
    }

    // Reference values at 6500K (temp = 65.0) for exact smooth join to 1.0 at 6500K
    constexpr double kRefG = 254.093;
    constexpr double kRefB = 250.090;

    outR = static_cast<float>(r / 255.0);
    outG = static_cast<float>(std::clamp(g / kRefG, 0.45, 1.0));
    // Keep a tiny blue floor (0.12) at 1900K so dark blue UI text remains legible and Windows accepts the ramp cleanly
    outB = static_cast<float>(std::clamp(0.12 + 0.88 * (b / kRefB), 0.12, 1.0));
}

ColorTempEngine::~ColorTempEngine() {
    RestoreAll();
}

void ColorTempEngine::BuildIdentityRamp(GammaRamp& out) noexcept {
    for (int i = 0; i < 256; ++i) {
        const WORD v = static_cast<WORD>(i * 257);
        out.r[i] = v;
        out.g[i] = v;
        out.b[i] = v;
    }
}

void ColorTempEngine::BuildScaledRamp(const GammaRamp& base, float rMul, float gMul, float bMul, GammaRamp& out) noexcept {
    for (int i = 0; i < 256; ++i) {
        out.r[i] = static_cast<WORD>(std::clamp(static_cast<int>(std::lround(base.r[i] * rMul)), 0, 65535));
        out.g[i] = static_cast<WORD>(std::clamp(static_cast<int>(std::lround(base.g[i] * gMul)), 0, 65535));
        out.b[i] = static_cast<WORD>(std::clamp(static_cast<int>(std::lround(base.b[i] * bMul)), 0, 65535));
    }
}

ColorTempEngine::SavedDisplayRamp* ColorTempEngine::EnsureSavedOriginal(const std::wstring& deviceName) {
    for (auto& s : saved_) {
        if (_wcsicmp(s.deviceName.c_str(), deviceName.c_str()) == 0) {
            return &s;
        }
    }

    SavedDisplayRamp entry{};
    entry.deviceName = deviceName;
    BuildIdentityRamp(entry.original);

    HDC dc = CreateDCW(L"DISPLAY", deviceName.c_str(), nullptr, nullptr);
    if (dc) {
        if (GetDeviceGammaRamp(dc, &entry.original)) {
            entry.hasOriginal = true;
        }
        DeleteDC(dc);
    }

    saved_.push_back(std::move(entry));
    return &saved_.back();
}

void ColorTempEngine::Apply(const std::vector<MonitorInfo>& monitors, bool enabled, int kelvin) {
    const int k = ClampKelvin(kelvin);
    if (!enabled || k >= kKelvinDaylight) {
        RestoreAll();
        return;
    }

    float rMul = 1.0f, gMul = 1.0f, bMul = 1.0f;
    KelvinToRgbMultipliers(k, rMul, gMul, bMul);

    for (const auto& m : monitors) {
        if (m.deviceName.empty()) continue;
        auto* orig = EnsureSavedOriginal(m.deviceName);
        if (!orig) continue;

        GammaRamp ramp{};
        BuildScaledRamp(orig->original, rMul, gMul, bMul, ramp);

        HDC dc = CreateDCW(L"DISPLAY", m.deviceName.c_str(), nullptr, nullptr);
        if (dc) {
            if (!SetDeviceGammaRamp(dc, &ramp)) {
                // Fallback: some drivers reject steep attenuation; retry with gentler blue floor (0.45)
                GammaRamp safeRamp{};
                BuildScaledRamp(orig->original, rMul, std::max(gMul, 0.65f), std::max(bMul, 0.45f), safeRamp);
                SetDeviceGammaRamp(dc, &safeRamp);
            }
            DeleteDC(dc);
        }
    }

    active_ = true;
    currentKelvin_ = k;
}

void ColorTempEngine::RestoreAll() noexcept {
    for (const auto& s : saved_) {
        HDC dc = CreateDCW(L"DISPLAY", s.deviceName.c_str(), nullptr, nullptr);
        if (dc) {
            GammaRamp ramp = s.original;
            if (!s.hasOriginal) {
                BuildIdentityRamp(ramp);
            }
            SetDeviceGammaRamp(dc, &ramp);
            DeleteDC(dc);
        }
    }
    saved_.clear();
    active_ = false;
    currentKelvin_ = kKelvinDaylight;
}

} // namespace bm
