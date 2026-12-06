#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace bm {

// Bounded, per-(monitorId, vcpCode) command coalescer with debounce window.
// Guarantees at most one pending command per unique (monitorId, vcpCode) pair (never unbounded).
// vcpCode == 0x10 represents normalized brightness (0..100); other codes represent raw VCP values.
struct CoalescedCommand {
    std::wstring monitorId;
    uint8_t      vcpCode = 0x10;
    uint32_t     targetValue = 100;
    uint64_t     readyAtMs = 0;

    // Backwards-compatible helper for brightness tests/callers
    int targetBrightness() const noexcept { return static_cast<int>(targetValue); }
};

class BrightnessCoalescer {
public:
    explicit BrightnessCoalescer(uint64_t debounceMs = 25) noexcept
        : debounceMs_(debounceMs) {}

    void SetDebounceMs(uint64_t ms) noexcept { debounceMs_ = ms; }
    uint64_t DebounceMs() const noexcept { return debounceMs_; }

    // Enqueue or overwrite pending normalized brightness (VCP 0x10).
    void Enqueue(const std::wstring& monitorId, int brightness, uint64_t nowMs, bool immediate = false) {
        EnqueueVcp(monitorId, 0x10, static_cast<uint32_t>(std::max(0, brightness)), nowMs, immediate);
    }

    // Enqueue or overwrite any VCP write for (monitorId, vcpCode).
    void EnqueueVcp(const std::wstring& monitorId, uint8_t vcpCode, uint32_t value,
                    uint64_t nowMs, bool immediate = false) {
        const uint64_t readyAt = immediate ? nowMs : (nowMs + debounceMs_);
        for (auto& item : pending_) {
            if (item.monitorId == monitorId && item.vcpCode == vcpCode) {
                item.targetValue = value;
                item.readyAtMs = immediate ? nowMs : std::min(item.readyAtMs, readyAt);
                return;
            }
        }
        // Hard safety bound to prevent unbounded memory growth
        if (pending_.size() >= 128) {
            pending_.erase(pending_.begin());
        }
        pending_.push_back(CoalescedCommand{ monitorId, vcpCode, value, readyAt });
    }

    // Extract all commands whose readyAtMs <= nowMs.
    std::vector<CoalescedCommand> PopReady(uint64_t nowMs) {
        std::vector<CoalescedCommand> ready;
        auto it = pending_.begin();
        while (it != pending_.end()) {
            if (it->readyAtMs <= nowMs) {
                ready.push_back(std::move(*it));
                it = pending_.erase(it);
            } else {
                ++it;
            }
        }
        return ready;
    }

    // Milliseconds until the next command is ready, or UINT64_MAX if queue is empty.
    uint64_t NextWaitMs(uint64_t nowMs) const noexcept {
        if (pending_.empty()) {
            return UINT64_MAX;
        }
        uint64_t earliest = UINT64_MAX;
        for (const auto& item : pending_) {
            if (item.readyAtMs < earliest) {
                earliest = item.readyAtMs;
            }
        }
        return (earliest <= nowMs) ? 0ULL : (earliest - nowMs);
    }

    bool Empty() const noexcept { return pending_.empty(); }
    size_t Size() const noexcept { return pending_.size(); }
    void Clear() noexcept { pending_.clear(); }

private:
    uint64_t debounceMs_;
    std::vector<CoalescedCommand> pending_;
};

} // namespace bm
