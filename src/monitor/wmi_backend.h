#pragma once

#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

struct IWbemLocator;
struct IWbemServices;

namespace bm {

struct WmiDisplayBrightness {
    std::wstring         instanceName;
    int                  currentBrightness = 100;
    std::vector<uint8_t> levels;
};

// Strictly lazy WMI root\wmi backend for laptop internal displays.
// Allocates zero COM/WMI resources until QueryDisplays/SetBrightness is invoked,
// and releases all WMI COM interfaces when Release() is called on worker idle.
class WmiBrightnessBackend {
public:
    WmiBrightnessBackend() = default;
    ~WmiBrightnessBackend();

    WmiBrightnessBackend(const WmiBrightnessBackend&) = delete;
    WmiBrightnessBackend& operator=(const WmiBrightnessBackend&) = delete;

    // Query active internal displays exposing WmiMonitorBrightness.
    bool QueryDisplays(std::vector<WmiDisplayBrightness>& outDisplays);

    // Set brightness (0..100, snapped to supported level) for a WMI instance.
    bool SetBrightness(const std::wstring& instanceName, uint8_t level);

    // Release WMI COM interfaces (keeps process footprint minimal when idle).
    void Release() noexcept;

    // Call once on thread shutdown if COM was initialized on this thread.
    void UninitializeThread() noexcept;

private:
    bool EnsureConnected();

    bool           comInitialized_ = false;
    IWbemLocator*  locator_ = nullptr;
    IWbemServices* services_ = nullptr;
};

} // namespace bm
