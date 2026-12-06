#include "ui/hotkeys.h"
#include <commctrl.h>

namespace bm {

std::wstring FormatHotkeyString(UINT modifiers, UINT vk) {
    if (vk == 0) return L"None";
    std::wstring out;
    if (modifiers & MOD_CONTROL) out += L"Ctrl+";
    if (modifiers & MOD_ALT)     out += L"Alt+";
    if (modifiers & MOD_SHIFT)   out += L"Shift+";
    if (modifiers & MOD_WIN)     out += L"Win+";

    switch (vk) {
        case VK_UP:     out += L"Up"; break;
        case VK_DOWN:   out += L"Down"; break;
        case VK_LEFT:   out += L"Left"; break;
        case VK_RIGHT:  out += L"Right"; break;
        case VK_BACK:   out += L"Backspace"; break;
        case VK_SPACE:  out += L"Space"; break;
        case VK_PRIOR:  out += L"PgUp"; break;
        case VK_NEXT:   out += L"PgDn"; break;
        case VK_HOME:   out += L"Home"; break;
        case VK_END:    out += L"End"; break;
        case VK_DELETE: out += L"Delete"; break;
        case VK_INSERT: out += L"Insert"; break;
        case VK_ADD:    out += L"Num+"; break;
        case VK_SUBTRACT: out += L"Num-"; break;
        default: {
            if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) {
                out.push_back(static_cast<wchar_t>(vk));
            } else if (vk >= VK_F1 && vk <= VK_F24) {
                wchar_t buf[16]{};
                wsprintfW(buf, L"F%u", static_cast<unsigned>(vk - VK_F1 + 1));
                out += buf;
            } else {
                const UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
                wchar_t keyName[64]{};
                if (GetKeyNameTextW(static_cast<LONG>(scan << 16), keyName, 64) > 0) {
                    out += keyName;
                } else {
                    wchar_t buf[16]{};
                    wsprintfW(buf, L"0x%02X", vk);
                    out += buf;
                }
            }
            break;
        }
    }
    return out;
}

UINT HotkeyCtrlToModFlags(BYTE hkFlags) noexcept {
    UINT m = 0;
    if (hkFlags & HOTKEYF_CONTROL) m |= MOD_CONTROL;
    if (hkFlags & HOTKEYF_ALT)     m |= MOD_ALT;
    if (hkFlags & HOTKEYF_SHIFT)   m |= MOD_SHIFT;
    return m;
}

BYTE ModFlagsToHotkeyCtrl(UINT modifiers) noexcept {
    BYTE f = 0;
    if (modifiers & MOD_CONTROL) f |= HOTKEYF_CONTROL;
    if (modifiers & MOD_ALT)     f |= HOTKEYF_ALT;
    if (modifiers & MOD_SHIFT)   f |= HOTKEYF_SHIFT;
    return f;
}

HotkeyManager::~HotkeyManager() {
    UnregisterAll();
}

void HotkeyManager::UnregisterAll() noexcept {
    if (!hwnd_) return;
    for (int id = 1; id <= 6; ++id) {
        if (registered_[id]) {
            UnregisterHotKey(hwnd_, id);
            registered_[id] = false;
        }
    }
}

bool HotkeyManager::RegisterOne(const HotkeyBinding& hk, bool noRepeat) {
    const int id = static_cast<int>(hk.id);
    if (!hwnd_ || id < 1 || id > 6 || !hk.enabled || hk.vk == 0) {
        return false;
    }
    const UINT mods = hk.modifiers | (noRepeat ? MOD_NOREPEAT : 0U);
    if (RegisterHotKey(hwnd_, id, mods, hk.vk)) {
        registered_[id] = true;
        return true;
    }
    return false;
}

void HotkeyManager::ApplyConfig(HWND hwnd, const AppConfig& cfg, bool forceRecovery) {
    UnregisterAll();
    hwnd_ = hwnd;
    if (!hwnd_) return;

    if (cfg.hotkeysEnabled) {
        RegisterOne(cfg.hkBrightnessUp,   false);
        RegisterOne(cfg.hkBrightnessDown, false);
        RegisterOne(cfg.hkPresetNight,    true);
        RegisterOne(cfg.hkPresetWork,     true);
        RegisterOne(cfg.hkPresetDay,      true);
    }

    // Always ensure emergency dimming recovery shortcut is active when dimming is enabled/active
    if (cfg.hotkeysEnabled || forceRecovery) {
        HotkeyBinding rec = cfg.hkRecoverDimming;
        if (forceRecovery && (!rec.enabled || rec.vk == 0)) {
            rec.enabled = true;
            rec.modifiers = MOD_CONTROL | MOD_ALT;
            rec.vk = VK_BACK;
        }
        RegisterOne(rec, true);
    }
}

} // namespace bm
