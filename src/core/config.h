#pragma once

#include "core/types.h"
#include <string>
#include <vector>

namespace bm {

// Resolves config path: portable BrightnessMini.ini beside EXE when writable and not under Program Files;
// otherwise %LOCALAPPDATA%\BrightnessMini\BrightnessMini.ini.
std::wstring ResolveConfigPath();

// Resolves capability cache path alongside config file (BrightnessMini.caps.ini).
std::wstring ResolveCapsCachePath(const std::wstring& configPath);

// Pure serialization helpers (also unit-tested directly without filesystem side effects).
std::string SerializeConfig(const AppConfig& cfg);
bool ParseConfigText(const std::string& utf8, AppConfig& cfg);

// Load/Save from/to disk using atomic temp-file replacement.
bool LoadConfig(const std::wstring& path, AppConfig& cfg);
bool SaveConfig(const std::wstring& path, const AppConfig& cfg);

// Local profile import/export helpers (portable INI format).
std::string SerializeProfile(const MonitorProfile& profile);
bool ParseProfileText(const std::string& utf8, MonitorProfile& outProfile);
bool ExportProfileToFile(const std::wstring& path, const MonitorProfile& profile);
bool ImportProfileFromFile(const std::wstring& path, MonitorProfile& outProfile);

// Local monitor capability cache (avoids redundant DDC/CI capability queries).
bool SaveCapabilityCache(const std::wstring& path, const std::vector<MonitorCapabilitySet>& capsList);
bool LoadCapabilityCache(const std::wstring& path, std::vector<MonitorCapabilitySet>& outCapsList);

} // namespace bm
