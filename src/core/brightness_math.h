#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace bm {

// Maximum software dimming opacity (85% -> alpha 216/255) so screen is never completely blacked out.
constexpr int     kMaxSoftwareDimPercent = 80;
constexpr uint8_t kMaxOverlayAlpha       = 216;

constexpr int ClampBrightness(int value) noexcept {
    return std::clamp(value, 0, 100);
}

constexpr int ClampSoftwareDim(int value) noexcept {
    return std::clamp(value, 0, kMaxSoftwareDimPercent);
}

// Enforce per-monitor user-defined minimum and maximum brightness bounds.
constexpr int ApplyBrightnessLimits(int value, int minLimit, int maxLimit) noexcept {
    const int lo = ClampBrightness(minLimit);
    const int hi = std::max(lo, ClampBrightness(maxLimit));
    return std::clamp(ClampBrightness(value), lo, hi);
}

// Convert normalized 0..100% into hardware raw [minRaw, maxRaw] with nearest-integer rounding.
constexpr uint32_t NormalizedToRaw(int percent, uint32_t minRaw, uint32_t maxRaw) noexcept {
    if (maxRaw <= minRaw) {
        return minRaw;
    }
    const uint32_t clamped = static_cast<uint32_t>(ClampBrightness(percent));
    const uint64_t span = static_cast<uint64_t>(maxRaw - minRaw);
    const uint64_t scaled = (span * clamped + 50ULL) / 100ULL;
    return minRaw + static_cast<uint32_t>(scaled);
}

// Convert hardware raw [minRaw, maxRaw] into normalized 0..100% with nearest-integer rounding.
constexpr int RawToNormalized(uint32_t raw, uint32_t minRaw, uint32_t maxRaw) noexcept {
    if (maxRaw <= minRaw) {
        return 100;
    }
    if (raw <= minRaw) {
        return 0;
    }
    if (raw >= maxRaw) {
        return 100;
    }
    const uint64_t span = static_cast<uint64_t>(maxRaw - minRaw);
    const uint64_t offset = static_cast<uint64_t>(raw - minRaw);
    const uint64_t pct = (offset * 100ULL + span / 2ULL) / span;
    return ClampBrightness(static_cast<int>(pct));
}

// Snap a requested 0..100% value to the nearest discrete WMI brightness level.
inline uint8_t SnapToWmiLevel(int percent, const std::vector<uint8_t>& levels) noexcept {
    const int target = ClampBrightness(percent);
    if (levels.empty()) {
        return static_cast<uint8_t>(target);
    }
    uint8_t best = levels[0];
    int bestDiff = std::abs(static_cast<int>(best) - target);
    for (uint8_t lvl : levels) {
        const int diff = std::abs(static_cast<int>(lvl) - target);
        if (diff < bestDiff) {
            bestDiff = diff;
            best = lvl;
        }
    }
    return best;
}

// Compute alpha byte (0..kMaxOverlayAlpha) for software dimming overlay.
constexpr uint8_t ComputeOverlayAlpha(bool softwareOnly, int brightnessPercent, int softwareDimPercent) noexcept {
    if (softwareOnly) {
        const int dimmed = 100 - ClampBrightness(brightnessPercent);
        if (dimmed <= 0) return 0;
        const uint32_t alpha = (static_cast<uint32_t>(dimmed) * kMaxOverlayAlpha + 50U) / 100U;
        return static_cast<uint8_t>(std::min<uint32_t>(alpha, kMaxOverlayAlpha));
    }
    const int extra = ClampSoftwareDim(softwareDimPercent);
    if (extra <= 0) return 0;
    const uint32_t alpha = (static_cast<uint32_t>(extra) * kMaxOverlayAlpha + (kMaxSoftwareDimPercent / 2)) / kMaxSoftwareDimPercent;
    return static_cast<uint8_t>(std::min<uint32_t>(alpha, kMaxOverlayAlpha));
}

// Compute average master brightness across monitors.
inline int ComputeMasterBrightness(const std::vector<int>& values) noexcept {
    if (values.empty()) return 100;
    int sum = 0;
    for (int v : values) {
        sum += ClampBrightness(v);
    }
    return ClampBrightness((sum + static_cast<int>(values.size()) / 2) / static_cast<int>(values.size()));
}

// Pure calendar/clock scheduling helper: milliseconds until next occurrence of targetHour:targetMinute
// given current local hour/minute/second. Always returns >= 1000 ms (wraps to tomorrow if <= now).
constexpr uint64_t ComputeMsUntilClockTime(int curHour, int curMin, int curSec, int targetHour, int targetMin) noexcept {
    const int nowSec = std::clamp(curHour, 0, 23) * 3600 + std::clamp(curMin, 0, 59) * 60 + std::clamp(curSec, 0, 59);
    const int tgtSec = std::clamp(targetHour, 0, 23) * 3600 + std::clamp(targetMin, 0, 59) * 60;
    int diffSec = tgtSec - nowSec;
    if (diffSec <= 0) {
        diffSec += 24 * 3600;
    }
    return static_cast<uint64_t>(diffSec) * 1000ULL;
}

// Pure adaptive inactivity scheduler helper: given thresholdMs and currentIdleMs,
// returns 0 if already idle past threshold, otherwise exact ms remaining until threshold.
constexpr uint64_t ComputeRemainingInactivityMs(uint64_t thresholdMs, uint64_t currentIdleMs) noexcept {
    if (thresholdMs == 0 || currentIdleMs >= thresholdMs) {
        return 0ULL;
    }
    return thresholdMs - currentIdleMs;
}

} // namespace bm
