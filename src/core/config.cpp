#include "core/config.h"
#include "core/brightness_math.h"

#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <cstdlib>
#include <string_view>

namespace bm {

namespace {

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::string_view Trim(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return sv;
}

int ParseInt(std::string_view sv, int fallback) {
    sv = Trim(sv);
    if (sv.empty()) return fallback;
    char buf[32]{};
    const size_t n = std::min(sv.size(), sizeof(buf) - 1);
    std::copy_n(sv.data(), n, buf);
    char* end = nullptr;
    long val = std::strtol(buf, &end, 10);
    if (end == buf) return fallback;
    return static_cast<int>(val);
}

uint64_t ParseUint64Hex(std::string_view sv, uint64_t fallback = 0) {
    sv = Trim(sv);
    if (sv.empty()) return fallback;
    char buf[32]{};
    const size_t n = std::min(sv.size(), sizeof(buf) - 1);
    std::copy_n(sv.data(), n, buf);
    char* end = nullptr;
    unsigned long long val = std::strtoull(buf, &end, 16);
    if (end == buf) return fallback;
    return static_cast<uint64_t>(val);
}

bool ParseBool(std::string_view sv, bool fallback) {
    sv = Trim(sv);
    if (sv == "1" || sv == "true" || sv == "TRUE" || sv == "yes") return true;
    if (sv == "0" || sv == "false" || sv == "FALSE" || sv == "no") return false;
    return fallback;
}

std::string EncodeToken(const std::wstring& w) {
    const std::string u = WideToUtf8(w);
    std::string out;
    out.reserve(u.size() + 8);
    static constexpr char kHex[] = "0123456789ABCDEF";
    for (unsigned char c : u) {
        if (c == '=' || c == ',' || c == '|' || c == '%' || c == '\r' || c == '\n' || c == '[' || c == ']' || c < 0x20) {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0xF]);
            out.push_back(kHex[c & 0xF]);
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

std::string EncodeAscii(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    static constexpr char kHex[] = "0123456789ABCDEF";
    for (unsigned char c : s) {
        if (c == '%' || c == '\r' || c == '\n' || c < 0x20) {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0xF]);
            out.push_back(kHex[c & 0xF]);
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

int HexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

std::string DecodeRaw(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (size_t i = 0; i < sv.size(); ++i) {
        if (sv[i] == '%' && i + 2 < sv.size()) {
            const int hi = HexVal(sv[i + 1]);
            const int lo = HexVal(sv[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(sv[i]);
    }
    return out;
}

std::wstring DecodeToken(std::string_view sv) {
    return Utf8ToWide(DecodeRaw(sv));
}

std::vector<std::string_view> SplitCsv(std::string_view sv, char sep = ',') {
    std::vector<std::string_view> parts;
    size_t pos = 0;
    while (pos <= sv.size()) {
        size_t next = sv.find(sep, pos);
        if (next == std::string_view::npos) {
            parts.push_back(sv.substr(pos));
            break;
        }
        parts.push_back(sv.substr(pos, next - pos));
        pos = next + 1;
    }
    return parts;
}

void SerializeHotkey(std::string& out, const char* name, const HotkeyBinding& hk) {
    char line[96]{};
    wsprintfA(line, "%s=%u,%u,%d\r\n", name, hk.modifiers, hk.vk, hk.enabled ? 1 : 0);
    out += line;
}

void ParseHotkey(std::string_view val, HotkeyBinding& hk) {
    const auto parts = SplitCsv(val, ',');
    if (parts.size() < 3) return;
    hk.modifiers = static_cast<UINT>(ParseInt(parts[0], static_cast<int>(hk.modifiers)));
    hk.vk        = static_cast<UINT>(ParseInt(parts[1], static_cast<int>(hk.vk)));
    hk.enabled   = ParseBool(parts[2], hk.enabled);
}

bool IsDirectoryWritable(const std::wstring& dir) {
    const std::wstring probe = dir + L"\\.bm_write_probe.tmp";
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    CloseHandle(h);
    return true;
}

bool PathStartsWithI(const std::wstring& path, const std::wstring& prefix) {
    if (prefix.empty() || path.size() < prefix.size()) return false;
    return _wcsnicmp(path.c_str(), prefix.c_str(), prefix.size()) == 0;
}

bool ReadTextFile(const std::wstring& path, std::string& outData) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 2 * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }
    outData.resize(static_cast<size_t>(sz.QuadPart));
    DWORD read = 0;
    const BOOL ok = ReadFile(h, outData.data(), static_cast<DWORD>(outData.size()), &read, nullptr);
    CloseHandle(h);
    if (!ok) return false;
    outData.resize(read);
    return true;
}

bool WriteTextFileAtomic(const std::wstring& path, const std::string& data) {
    const std::wstring tmpPath = path + L".tmp";
    HANDLE h = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
    CloseHandle(h);
    if (!ok || written != data.size()) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    if (!MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    return true;
}

std::string SerializeProfileEntryValue(const ProfileMonitorEntry& e) {
    char buf[160]{};
    wsprintfA(buf, "%d,%d,%d,%u,%d,%u,%d,%u,%d,%u",
              ClampBrightness(e.brightness), ClampSoftwareDim(e.softwareDim),
              e.hasContrast ? 1 : 0, e.contrast,
              e.hasSharpness ? 1 : 0, e.sharpness,
              e.hasColorTemp ? 1 : 0, e.colorTemp,
              e.hasVolume ? 1 : 0, e.volume);
    return buf;
}

ProfileMonitorEntry ParseProfileEntryValue(const std::wstring& monId, std::string_view val) {
    ProfileMonitorEntry e{};
    e.monitorId = monId;
    const auto p = SplitCsv(val, ',');
    if (p.size() >= 1) e.brightness  = ClampBrightness(ParseInt(p[0], 100));
    if (p.size() >= 2) e.softwareDim = ClampSoftwareDim(ParseInt(p[1], 0));
    if (p.size() >= 4) { e.hasContrast  = ParseBool(p[2], false); e.contrast  = static_cast<uint32_t>(std::max(0, ParseInt(p[3], 50))); }
    if (p.size() >= 6) { e.hasSharpness = ParseBool(p[4], false); e.sharpness = static_cast<uint32_t>(std::max(0, ParseInt(p[5], 50))); }
    if (p.size() >= 8) { e.hasColorTemp = ParseBool(p[6], false); e.colorTemp = static_cast<uint32_t>(std::max(0, ParseInt(p[7], 0))); }
    if (p.size() >= 10){ e.hasVolume    = ParseBool(p[8], false); e.volume    = static_cast<uint32_t>(std::max(0, ParseInt(p[9], 50))); }
    return e;
}

} // namespace

std::wstring ResolveConfigPath() {
    wchar_t exePath[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring exeDir;
    if (len > 0 && len < MAX_PATH) {
        exeDir.assign(exePath, len);
        const size_t slash = exeDir.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            exeDir.resize(slash);
        }
    }

    if (!exeDir.empty()) {
        const std::wstring localIni = exeDir + L"\\BrightnessMini.ini";
        if (GetFileAttributesW(localIni.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return localIni;
        }

        wchar_t pf[MAX_PATH]{};
        wchar_t pf86[MAX_PATH]{};
        GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH);
        GetEnvironmentVariableW(L"ProgramFiles(x86)", pf86, MAX_PATH);
        const bool inProgramFiles =
            (pf[0] && PathStartsWithI(exeDir, pf)) ||
            (pf86[0] && PathStartsWithI(exeDir, pf86));

        if (!inProgramFiles && IsDirectoryWritable(exeDir)) {
            return localIni;
        }
    }

    wchar_t appData[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, appData))) {
        std::wstring dir = std::wstring(appData) + L"\\BrightnessMini";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\BrightnessMini.ini";
    }

    return L"BrightnessMini.ini";
}

std::wstring ResolveCapsCachePath(const std::wstring& configPath) {
    const size_t dot = configPath.find_last_of(L'.');
    if (dot != std::wstring::npos) {
        return configPath.substr(0, dot) + L".caps.ini";
    }
    return configPath + L".caps.ini";
}

std::string SerializeConfig(const AppConfig& cfg) {
    std::string out;
    out.reserve(2048);

    char buf[160]{};
    out += "[General]\r\n";
    wsprintfA(buf, "StepSize=%d\r\n", std::clamp(cfg.stepSize, 1, 25));
    out += buf;
    wsprintfA(buf, "WheelStep=%d\r\n", std::clamp(cfg.wheelStep, 1, 25));
    out += buf;
    wsprintfA(buf, "EcoMode=%d\r\n", cfg.ecoMode ? 1 : 0);
    out += buf;
    wsprintfA(buf, "EnableSoftwareDimming=%d\r\n", cfg.enableSoftwareDimming ? 1 : 0);
    out += buf;
    wsprintfA(buf, "SmoothTransitions=%d\r\n", cfg.smoothTransitions ? 1 : 0);
    out += buf;
    wsprintfA(buf, "SyncOnPopupOpen=%d\r\n", cfg.syncOnPopupOpen ? 1 : 0);
    out += buf;
    wsprintfA(buf, "EnableTransparency=%d\r\n", cfg.enableTransparency ? 1 : 0);
    out += buf;
    wsprintfA(buf, "RestoreOnStartup=%d\r\n", cfg.restoreOnStartup ? 1 : 0);
    out += buf;
    wsprintfA(buf, "RestoreOnResume=%d\r\n", cfg.restoreOnResume ? 1 : 0);
    out += buf;
    wsprintfA(buf, "HotkeysEnabled=%d\r\n", cfg.hotkeysEnabled ? 1 : 0);
    out += buf;

    out += "\r\n[Power]\r\n";
    wsprintfA(buf, "InactivityOffMinutes=%d\r\n", std::clamp(cfg.power.inactivityOffMinutes, 0, 720));
    out += buf;
    wsprintfA(buf, "PcWarningSeconds=%d\r\n", std::clamp(cfg.power.pcWarningSeconds, 5, 300));
    out += buf;
    wsprintfA(buf, "NotifyBeforeAction=%d\r\n", cfg.power.notifyBeforeAction ? 1 : 0);
    out += buf;

    out += "\r\n[Flux]\r\n";
    wsprintfA(buf, "Enabled=%d\r\n", cfg.flux.enabled ? 1 : 0); out += buf;
    wsprintfA(buf, "Kelvin=%d\r\n", std::clamp(cfg.flux.kelvin, 1900, 6500)); out += buf;
    wsprintfA(buf, "AutoSchedule=%d\r\n", cfg.flux.autoSchedule ? 1 : 0); out += buf;
    wsprintfA(buf, "SunsetHour=%d\r\n", std::clamp(cfg.flux.sunsetHour, 0, 23)); out += buf;
    wsprintfA(buf, "SunsetMinute=%d\r\n", std::clamp(cfg.flux.sunsetMinute, 0, 59)); out += buf;
    wsprintfA(buf, "SunriseHour=%d\r\n", std::clamp(cfg.flux.sunriseHour, 0, 23)); out += buf;
    wsprintfA(buf, "SunriseMinute=%d\r\n", std::clamp(cfg.flux.sunriseMinute, 0, 59)); out += buf;
    wsprintfA(buf, "NightKelvin=%d\r\n", std::clamp(cfg.flux.nightKelvin, 1900, 6500)); out += buf;

    out += "\r\n[Presets]\r\n";
    wsprintfA(buf, "Night=%d\r\n",   ClampBrightness(cfg.presets.night));   out += buf;
    wsprintfA(buf, "Reading=%d\r\n", ClampBrightness(cfg.presets.reading)); out += buf;
    wsprintfA(buf, "Work=%d\r\n",    ClampBrightness(cfg.presets.work));    out += buf;
    wsprintfA(buf, "Gaming=%d\r\n",  ClampBrightness(cfg.presets.gaming));  out += buf;
    wsprintfA(buf, "Day=%d\r\n",     ClampBrightness(cfg.presets.day));     out += buf;

    out += "\r\n[Hotkeys]\r\n";
    SerializeHotkey(out, "BrightnessUp",   cfg.hkBrightnessUp);
    SerializeHotkey(out, "BrightnessDown", cfg.hkBrightnessDown);
    SerializeHotkey(out, "PresetNight",    cfg.hkPresetNight);
    SerializeHotkey(out, "PresetWork",     cfg.hkPresetWork);
    SerializeHotkey(out, "PresetDay",      cfg.hkPresetDay);
    SerializeHotkey(out, "RecoverDimming", cfg.hkRecoverDimming);

    out += "\r\n[Monitors]\r\n";
    for (const auto& m : cfg.monitors) {
        if (m.id.empty()) continue;
        out += EncodeToken(m.id);
        wsprintfA(buf, "=%d,%d,%d,", ClampBrightness(m.brightness), ClampSoftwareDim(m.softwareDim), m.hidden ? 1 : 0);
        out += buf;
        out += EncodeToken(m.customName);
        wsprintfA(buf, ",%d,%d,%d,%d\r\n",
                  ClampBrightness(m.minBrightness),
                  std::max(ClampBrightness(m.minBrightness), ClampBrightness(m.maxBrightness)),
                  m.controlEnabled ? 1 : 0,
                  m.syncSelected ? 1 : 0);
        out += buf;
    }

    for (const auto& prof : cfg.profiles) {
        if (prof.name.empty()) continue;
        out += "\r\n[Profile:";
        out += EncodeToken(prof.name);
        out += "]\r\n";
        for (const auto& e : prof.entries) {
            if (e.monitorId.empty()) continue;
            out += EncodeToken(e.monitorId);
            out.push_back('=');
            out += SerializeProfileEntryValue(e);
            out += "\r\n";
        }
    }

    return out;
}

bool ParseConfigText(const std::string& utf8, AppConfig& cfg) {
    std::string section;
    size_t pos = 0;

    if (utf8.size() >= 3 &&
        static_cast<unsigned char>(utf8[0]) == 0xEF &&
        static_cast<unsigned char>(utf8[1]) == 0xBB &&
        static_cast<unsigned char>(utf8[2]) == 0xBF) {
        pos = 3;
    }

    while (pos < utf8.size()) {
        size_t eol = utf8.find('\n', pos);
        if (eol == std::string::npos) eol = utf8.size();
        std::string_view line = Trim(std::string_view(utf8.data() + pos, eol - pos));
        pos = (eol < utf8.size()) ? (eol + 1) : utf8.size();

        if (line.empty() || line[0] == ';' || line[0] == '#') continue;

        if (line.front() == '[' && line.back() == ']') {
            section.assign(line.substr(1, line.size() - 2));
            if (section.rfind("Profile:", 0) == 0) {
                const std::wstring profName = DecodeToken(std::string_view(section).substr(8));
                if (!profName.empty()) {
                    bool exists = false;
                    for (const auto& p : cfg.profiles) {
                        if (p.name == profName) { exists = true; break; }
                    }
                    if (!exists) {
                        cfg.profiles.push_back(MonitorProfile{ profName, {} });
                    }
                }
            }
            continue;
        }

        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) continue;
        const std::string_view key = Trim(line.substr(0, eq));
        const std::string_view val = Trim(line.substr(eq + 1));

        if (section == "General") {
            if (key == "StepSize") cfg.stepSize = std::clamp(ParseInt(val, 5), 1, 25);
            else if (key == "WheelStep") cfg.wheelStep = std::clamp(ParseInt(val, 5), 1, 25);
            else if (key == "EcoMode") cfg.ecoMode = ParseBool(val, false);
            else if (key == "EnableSoftwareDimming") cfg.enableSoftwareDimming = ParseBool(val, false);
            else if (key == "SmoothTransitions") cfg.smoothTransitions = ParseBool(val, true);
            else if (key == "SyncOnPopupOpen") cfg.syncOnPopupOpen = ParseBool(val, true);
            else if (key == "EnableTransparency") cfg.enableTransparency = ParseBool(val, true);
            else if (key == "RestoreOnStartup") cfg.restoreOnStartup = ParseBool(val, true);
            else if (key == "RestoreOnResume") cfg.restoreOnResume = ParseBool(val, true);
            else if (key == "HotkeysEnabled") cfg.hotkeysEnabled = ParseBool(val, true);
        } else if (section == "Power") {
            if (key == "InactivityOffMinutes") cfg.power.inactivityOffMinutes = std::clamp(ParseInt(val, 0), 0, 720);
            else if (key == "PcWarningSeconds") cfg.power.pcWarningSeconds = std::clamp(ParseInt(val, 60), 5, 300);
            else if (key == "NotifyBeforeAction") cfg.power.notifyBeforeAction = ParseBool(val, true);
        } else if (section == "Flux") {
            if (key == "Enabled") cfg.flux.enabled = ParseBool(val, false);
            else if (key == "Kelvin") cfg.flux.kelvin = std::clamp(ParseInt(val, 3400), 1900, 6500);
            else if (key == "AutoSchedule") cfg.flux.autoSchedule = ParseBool(val, false);
            else if (key == "SunsetHour") cfg.flux.sunsetHour = std::clamp(ParseInt(val, 20), 0, 23);
            else if (key == "SunsetMinute") cfg.flux.sunsetMinute = std::clamp(ParseInt(val, 0), 0, 59);
            else if (key == "SunriseHour") cfg.flux.sunriseHour = std::clamp(ParseInt(val, 7), 0, 23);
            else if (key == "SunriseMinute") cfg.flux.sunriseMinute = std::clamp(ParseInt(val, 0), 0, 59);
            else if (key == "NightKelvin") cfg.flux.nightKelvin = std::clamp(ParseInt(val, 3200), 1900, 6500);
        } else if (section == "Presets") {
            if (key == "Night") cfg.presets.night = ClampBrightness(ParseInt(val, 20));
            else if (key == "Reading") cfg.presets.reading = ClampBrightness(ParseInt(val, 45));
            else if (key == "Work") cfg.presets.work = ClampBrightness(ParseInt(val, 65));
            else if (key == "Gaming") cfg.presets.gaming = ClampBrightness(ParseInt(val, 85));
            else if (key == "Day") cfg.presets.day = ClampBrightness(ParseInt(val, 100));
        } else if (section == "Hotkeys") {
            if (key == "BrightnessUp") ParseHotkey(val, cfg.hkBrightnessUp);
            else if (key == "BrightnessDown") ParseHotkey(val, cfg.hkBrightnessDown);
            else if (key == "PresetNight") ParseHotkey(val, cfg.hkPresetNight);
            else if (key == "PresetWork") ParseHotkey(val, cfg.hkPresetWork);
            else if (key == "PresetDay") ParseHotkey(val, cfg.hkPresetDay);
            else if (key == "RecoverDimming") ParseHotkey(val, cfg.hkRecoverDimming);
        } else if (section == "Monitors") {
            const std::wstring monId = DecodeToken(key);
            if (!monId.empty()) {
                const auto parts = SplitCsv(val, ',');
                const int br  = parts.size() >= 1 ? ClampBrightness(ParseInt(parts[0], 100)) : 100;
                const int dim = parts.size() >= 2 ? ClampSoftwareDim(ParseInt(parts[1], 0)) : 0;
                const bool hid = parts.size() >= 3 ? ParseBool(parts[2], false) : false;
                const std::wstring cname = parts.size() >= 4 ? DecodeToken(parts[3]) : L"";
                const int minBr = parts.size() >= 5 ? ClampBrightness(ParseInt(parts[4], 0)) : 0;
                const int maxBr = parts.size() >= 6 ? std::max(minBr, ClampBrightness(ParseInt(parts[5], 100))) : 100;
                const bool ctrlEn = parts.size() >= 7 ? ParseBool(parts[6], true) : true;
                const bool syncSel = parts.size() >= 8 ? ParseBool(parts[7], true) : true;
                cfg.SetMonitorState(monId, br, dim);
                cfg.SetMonitorPrefs(monId, hid, cname, minBr, maxBr, ctrlEn, syncSel);
            }
        } else if (section.rfind("Profile:", 0) == 0) {
            const std::wstring profName = DecodeToken(std::string_view(section).substr(8));
            const std::wstring monId = DecodeToken(key);
            if (!profName.empty() && !monId.empty()) {
                for (auto& prof : cfg.profiles) {
                    if (prof.name == profName) {
                        prof.entries.push_back(ParseProfileEntryValue(monId, val));
                        break;
                    }
                }
            }
        }
    }
    return true;
}

bool LoadConfig(const std::wstring& path, AppConfig& cfg) {
    std::string data;
    if (!ReadTextFile(path, data)) return false;
    return ParseConfigText(data, cfg);
}

bool SaveConfig(const std::wstring& path, const AppConfig& cfg) {
    return WriteTextFileAtomic(path, SerializeConfig(cfg));
}

std::string SerializeProfile(const MonitorProfile& profile) {
    std::string out;
    out += "[BrightnessMiniProfile]\r\n";
    out += "Name=" + EncodeToken(profile.name) + "\r\n\r\n[Entries]\r\n";
    for (const auto& e : profile.entries) {
        if (e.monitorId.empty()) continue;
        out += EncodeToken(e.monitorId) + "=" + SerializeProfileEntryValue(e) + "\r\n";
    }
    return out;
}

bool ParseProfileText(const std::string& utf8, MonitorProfile& outProfile) {
    outProfile = MonitorProfile{};
    std::string section;
    size_t pos = 0;
    while (pos < utf8.size()) {
        size_t eol = utf8.find('\n', pos);
        if (eol == std::string::npos) eol = utf8.size();
        std::string_view line = Trim(std::string_view(utf8.data() + pos, eol - pos));
        pos = (eol < utf8.size()) ? (eol + 1) : utf8.size();
        if (line.empty() || line[0] == ';') continue;
        if (line.front() == '[' && line.back() == ']') {
            section.assign(line.substr(1, line.size() - 2));
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) continue;
        const std::string_view k = Trim(line.substr(0, eq));
        const std::string_view v = Trim(line.substr(eq + 1));
        if (section == "BrightnessMiniProfile" && k == "Name") {
            outProfile.name = DecodeToken(v);
        } else if (section == "Entries") {
            const std::wstring mid = DecodeToken(k);
            if (!mid.empty()) {
                outProfile.entries.push_back(ParseProfileEntryValue(mid, v));
            }
        }
    }
    return !outProfile.name.empty();
}

bool ExportProfileToFile(const std::wstring& path, const MonitorProfile& profile) {
    return WriteTextFileAtomic(path, SerializeProfile(profile));
}

bool ImportProfileFromFile(const std::wstring& path, MonitorProfile& outProfile) {
    std::string data;
    if (!ReadTextFile(path, data)) return false;
    return ParseProfileText(data, outProfile);
}

bool SaveCapabilityCache(const std::wstring& path, const std::vector<MonitorCapabilitySet>& capsList) {
    std::string out;
    out.reserve(4096);
    char buf[128]{};
    for (const auto& c : capsList) {
        if (c.monitorId.empty() || !c.probed) continue;
        out += "[Caps:";
        out += EncodeToken(c.monitorId);
        out += "]\r\n";
        wsprintfA(buf, "EdidHash=%016I64X\r\n", static_cast<unsigned long long>(c.edidHash));
        out += buf;
        out += "MccsVersion=" + EncodeToken(c.mccsVersion) + "\r\n";
        out += "FirmwareVersion=" + EncodeToken(c.firmwareVersion) + "\r\n";
        out += "Model=" + EncodeToken(c.modelFromCaps) + "\r\n";
        wsprintfA(buf, "CapsFlags=%u\r\nColorTempFlags=%u\r\n", c.capsFlags, c.colorTempFlags);
        out += buf;
        out += "RawCaps=" + EncodeAscii(c.rawCapsString) + "\r\n";
        for (const auto& f : c.features) {
            wsprintfA(buf, "VCP_%02X=%u,%d,%d,%d,%u,%u,",
                      f.code,
                      static_cast<unsigned>(f.status),
                      f.isContinuous ? 1 : 0,
                      f.isWriteOnly ? 1 : 0,
                      f.inCapsString ? 1 : 0,
                      f.currentValue,
                      f.maxValue);
            out += buf;
            for (size_t i = 0; i < f.allowedValues.size(); ++i) {
                char hb[12]{};
                wsprintfA(hb, i == 0 ? "%X" : " %X", f.allowedValues[i]);
                out += hb;
            }
            out += "\r\n";
        }
        out += "\r\n";
    }
    return WriteTextFileAtomic(path, out);
}

bool LoadCapabilityCache(const std::wstring& path, std::vector<MonitorCapabilitySet>& outCapsList) {
    outCapsList.clear();
    std::string data;
    if (!ReadTextFile(path, data)) return false;

    MonitorCapabilitySet* cur = nullptr;
    size_t pos = 0;
    while (pos < data.size()) {
        size_t eol = data.find('\n', pos);
        if (eol == std::string::npos) eol = data.size();
        std::string_view line = Trim(std::string_view(data.data() + pos, eol - pos));
        pos = (eol < data.size()) ? (eol + 1) : data.size();
        if (line.empty() || line[0] == ';') continue;

        if (line.front() == '[' && line.back() == ']') {
            std::string_view sec = line.substr(1, line.size() - 2);
            if (sec.rfind("Caps:", 0) == 0) {
                MonitorCapabilitySet entry{};
                entry.monitorId = DecodeToken(sec.substr(5));
                entry.probed = true;
                entry.fromCache = true;
                outCapsList.push_back(std::move(entry));
                cur = &outCapsList.back();
            } else {
                cur = nullptr;
            }
            continue;
        }
        if (!cur) continue;
        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) continue;
        const std::string_view k = Trim(line.substr(0, eq));
        const std::string_view v = Trim(line.substr(eq + 1));

        if (k == "EdidHash") cur->edidHash = ParseUint64Hex(v, 0);
        else if (k == "MccsVersion") cur->mccsVersion = DecodeToken(v);
        else if (k == "FirmwareVersion") cur->firmwareVersion = DecodeToken(v);
        else if (k == "Model") cur->modelFromCaps = DecodeToken(v);
        else if (k == "CapsFlags") cur->capsFlags = static_cast<DWORD>(ParseInt(v, 0));
        else if (k == "ColorTempFlags") cur->colorTempFlags = static_cast<DWORD>(ParseInt(v, 0));
        else if (k == "RawCaps") cur->rawCapsString = DecodeRaw(v);
        else if (k.size() == 6 && k.rfind("VCP_", 0) == 0) {
            const int hi = HexVal(k[4]);
            const int lo = HexVal(k[5]);
            if (hi >= 0 && lo >= 0) {
                const auto parts = SplitCsv(v, ',');
                if (parts.size() >= 6) {
                    VcpFeatureInfo fi{};
                    fi.code = static_cast<uint8_t>((hi << 4) | lo);
                    fi.status = static_cast<VcpCapabilityStatus>(std::clamp(ParseInt(parts[0], 0), 0, 4));
                    fi.isContinuous = ParseBool(parts[1], true);
                    fi.isWriteOnly = ParseBool(parts[2], false);
                    fi.inCapsString = ParseBool(parts[3], false);
                    fi.currentValue = static_cast<uint32_t>(std::max(0, ParseInt(parts[4], 0)));
                    fi.maxValue = static_cast<uint32_t>(std::max(0, ParseInt(parts[5], 100)));
                    if (parts.size() >= 7 && !parts[6].empty()) {
                        const auto vals = SplitCsv(parts[6], ' ');
                        for (auto sv : vals) {
                            sv = Trim(sv);
                            if (!sv.empty()) {
                                fi.allowedValues.push_back(static_cast<uint32_t>(ParseUint64Hex(sv, 0)));
                            }
                        }
                    }
                    cur->features.push_back(std::move(fi));
                }
            }
        }
    }
    return !outCapsList.empty();
}

} // namespace bm
