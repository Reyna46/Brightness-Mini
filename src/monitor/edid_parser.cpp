#include "monitor/edid_parser.h"
#include <windows.h>
#include <algorithm>
#include <vector>

namespace bm {

namespace {

uint64_t Fnv1a64(const uint8_t* data, size_t len) noexcept {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

std::wstring TrimEdidAscii(const uint8_t* p, size_t maxLen) {
    std::wstring out;
    for (size_t i = 0; i < maxLen; ++i) {
        const uint8_t c = p[i];
        if (c == 0x0A || c == 0x00) break;
        if (c >= 0x20 && c < 0x7F) {
            out.push_back(static_cast<wchar_t>(c));
        }
    }
    while (!out.empty() && out.back() == L' ') out.pop_back();
    while (!out.empty() && out.front() == L' ') out.erase(out.begin());
    return out;
}

// Extract Registry subkey path from monitorDevicePath:
// e.g. \\?\DISPLAY#AOCB458#5&6cec636&0&UID4358#{e6f07b5f-...}
//   -> SYSTEM\CurrentControlSet\Enum\DISPLAY\AOCB458\5&6cec636&0&UID4358\Device Parameters
std::wstring BuildEdidRegistrySubkey(const std::wstring& devicePath) {
    const size_t pos = devicePath.find(L"DISPLAY#");
    if (pos == std::wstring::npos) return {};
    std::wstring tail = devicePath.substr(pos + 8); // after "DISPLAY#"
    const size_t h1 = tail.find(L'#');
    if (h1 == std::wstring::npos) return {};
    const std::wstring model = tail.substr(0, h1);
    const size_t h2 = tail.find(L'#', h1 + 1);
    const std::wstring instance = (h2 == std::wstring::npos)
        ? tail.substr(h1 + 1)
        : tail.substr(h1 + 1, h2 - h1 - 1);
    if (model.empty() || instance.empty()) return {};
    return L"SYSTEM\\CurrentControlSet\\Enum\\DISPLAY\\" + model + L"\\" + instance + L"\\Device Parameters";
}

} // namespace

const wchar_t* LookupManufacturerName(const std::wstring& pnpCode) noexcept {
    struct Entry { const wchar_t* code; const wchar_t* name; };
    static constexpr Entry kTable[] = {
        { L"AOC", L"AOC" },
        { L"HWP", L"HP" },
        { L"HPQ", L"HP" },
        { L"DEL", L"Dell" },
        { L"GSM", L"LG" },
        { L"LGD", L"LG Display" },
        { L"SAM", L"Samsung" },
        { L"SDC", L"Samsung Display" },
        { L"AUS", L"ASUS" },
        { L"ACI", L"ASUS" },
        { L"BNQ", L"BenQ" },
        { L"ACR", L"Acer" },
        { L"MSI", L"MSI" },
        { L"VSC", L"ViewSonic" },
        { L"GBT", L"Gigabyte" },
        { L"LEN", L"Lenovo" },
        { L"APP", L"Apple" },
        { L"PHL", L"Philips" },
        { L"ENC", L"EIZO" },
        { L"NEC", L"NEC" },
        { L"IVM", L"iiyama" },
        { L"SNY", L"Sony" },
        { L"SHP", L"Sharp" },
        { L"AUO", L"AU Optronics" },
        { L"BOE", L"BOE" },
        { L"CMN", L"Innolux" },
        { L"HKC", L"HKC" },
        { L"KTC", L"KTC" },
        { L"XMI", L"Xiaomi" }
    };
    for (const auto& e : kTable) {
        if (_wcsicmp(pnpCode.c_str(), e.code) == 0) {
            return e.name;
        }
    }
    return L"";
}

bool ParseEdidBlock(const uint8_t* data, size_t len, EdidInfo& out) {
    out = EdidInfo{};
    if (!data || len < 128) return false;

    // Validate 8-byte EDID header: 00 FF FF FF FF FF FF 00
    static constexpr uint8_t kHeader[8] = { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
    for (int i = 0; i < 8; ++i) {
        if (data[i] != kHeader[i]) return false;
    }

    out.valid = true;
    out.edidHash = Fnv1a64(data, len);

    // Bytes 8-9: 3-letter PNP manufacturer ID (5 bits per letter, big-endian)
    const uint16_t mfgBits = (static_cast<uint16_t>(data[8]) << 8) | data[9];
    wchar_t pnp[4]{};
    pnp[0] = static_cast<wchar_t>('A' + ((mfgBits >> 10) & 0x1F) - 1);
    pnp[1] = static_cast<wchar_t>('A' + ((mfgBits >> 5) & 0x1F) - 1);
    pnp[2] = static_cast<wchar_t>('A' + (mfgBits & 0x1F) - 1);
    pnp[3] = L'\0';
    out.manufacturerCode = pnp;
    const wchar_t* friendlyMfg = LookupManufacturerName(out.manufacturerCode);
    out.manufacturerName = (friendlyMfg && friendlyMfg[0]) ? friendlyMfg : out.manufacturerCode;

    // Bytes 10-11: Product code (little-endian)
    out.productCode = static_cast<uint16_t>(data[10] | (static_cast<uint16_t>(data[11]) << 8));

    // Bytes 12-15: 32-bit binary serial number (little-endian)
    const uint32_t binSerial = static_cast<uint32_t>(data[12]) |
                               (static_cast<uint32_t>(data[13]) << 8) |
                               (static_cast<uint32_t>(data[14]) << 16) |
                               (static_cast<uint32_t>(data[15]) << 24);

    // Bytes 16-17: Manufacture week & year
    out.mfgWeek = data[16];
    out.mfgYear = static_cast<uint16_t>(1990 + data[17]);

    // Four 18-byte descriptor blocks at offsets 54, 72, 90, 108
    for (int i = 0; i < 4; ++i) {
        const uint8_t* desc = data + 54 + i * 18;
        const uint16_t pixelClock = static_cast<uint16_t>(desc[0] | (static_cast<uint16_t>(desc[1]) << 8));
        if (pixelClock != 0) {
            // Detailed Timing Descriptor -> first one is preferred native resolution
            if (out.nativeWidth == 0 && out.nativeHeight == 0) {
                const uint32_t hActive = static_cast<uint32_t>(desc[2]) |
                                         (static_cast<uint32_t>(desc[4] & 0xF0) << 4);
                const uint32_t vActive = static_cast<uint32_t>(desc[5]) |
                                         (static_cast<uint32_t>(desc[7] & 0xF0) << 4);
                if (hActive >= 640 && vActive >= 480) {
                    out.nativeWidth = hActive;
                    out.nativeHeight = vActive;
                }
            }
        } else if (desc[2] == 0x00) {
            const uint8_t tag = desc[3];
            if (tag == 0xFC) {
                out.modelName = TrimEdidAscii(desc + 5, 13);
            } else if (tag == 0xFF) {
                out.serialNumber = TrimEdidAscii(desc + 5, 13);
            }
        }
    }

    if (out.serialNumber.empty() && binSerial != 0) {
        wchar_t sbuf[16]{};
        wsprintfW(sbuf, L"%08X", binSerial);
        out.serialNumber = sbuf;
    }

    // Build stable hardware identifier: PNP_PROD_SERIAL
    wchar_t hwBuf[96]{};
    if (!out.serialNumber.empty()) {
        wsprintfW(hwBuf, L"%s_%04X_%s", out.manufacturerCode.c_str(), out.productCode, out.serialNumber.c_str());
    } else {
        wsprintfW(hwBuf, L"%s_%04X", out.manufacturerCode.c_str(), out.productCode);
    }
    out.hardwareId = hwBuf;
    return true;
}

bool ReadEdidForDevicePath(const std::wstring& monitorDevicePath, EdidInfo& out) {
    out = EdidInfo{};
    const std::wstring subkey = BuildEdidRegistrySubkey(monitorDevicePath);
    if (subkey.empty()) return false;

    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, subkey.c_str(), 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }

    DWORD type = 0;
    DWORD size = 0;
    LSTATUS st = RegQueryValueExW(hKey, L"EDID", nullptr, &type, nullptr, &size);
    if (st != ERROR_SUCCESS || type != REG_BINARY || size < 128 || size > 4096) {
        RegCloseKey(hKey);
        return false;
    }

    std::vector<uint8_t> buf(size);
    st = RegQueryValueExW(hKey, L"EDID", nullptr, &type, buf.data(), &size);
    RegCloseKey(hKey);
    if (st != ERROR_SUCCESS || size < 128) return false;

    return ParseEdidBlock(buf.data(), size, out);
}

} // namespace bm
