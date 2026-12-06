#pragma once

#include "core/types.h"
#include <windows.h>
#include <string>

namespace bm {

// Pure formatting helpers (also unit-tested).
std::wstring FormatHotkeyString(UINT modifiers, UINT vk);
UINT HotkeyCtrlToModFlags(BYTE hkFlags) noexcept;
BYTE ModFlagsToHotkeyCtrl(UINT modifiers) noexcept;

class HotkeyManager {
public:
    HotkeyManager() = default;
    ~HotkeyManager();

    HotkeyManager(const HotkeyManager&) = delete;
    HotkeyManager& operator=(const HotkeyManager&) = delete;

    // Register all configured hotkeys on hwnd. Always registers emergency recovery when
    // forceRecovery is true (e.g., software dimming enabled or active).
    void ApplyConfig(HWND hwnd, const AppConfig& cfg, bool forceRecovery);

    void UnregisterAll() noexcept;

private:
    bool RegisterOne(const HotkeyBinding& hk, bool noRepeat);

    HWND hwnd_ = nullptr;
    bool registered_[7]{};
};

} // namespace bm
