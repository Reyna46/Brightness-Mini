#pragma once

#include "core/types.h"
#include <cstddef>
#include <cstdint>
#include <string>

namespace bm {

// Pure EDID 1.3/1.4 binary parser (unit-tested directly with real 128/384-byte captures).
bool ParseEdidBlock(const uint8_t* data, size_t len, EdidInfo& out);

// Lookup readable OEM name from 3-letter PNP manufacturer code (e.g. L"AOC" -> L"AOC", L"HWP" -> L"HP").
const wchar_t* LookupManufacturerName(const std::wstring& pnpCode) noexcept;

// Read-only registry lookup of EDID for a DisplayConfig monitorDevicePath (no admin required).
bool ReadEdidForDevicePath(const std::wstring& monitorDevicePath, EdidInfo& out);

} // namespace bm
