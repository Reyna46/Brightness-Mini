#pragma once

#include "core/types.h"
#include <cstdint>
#include <string>

namespace bm {

// Extensible protocol descriptor for future documented USB HID monitor controls / HDMI-CEC adapters.
enum class ExternalControlProtocol : uint8_t {
    StandardDdcMccs = 0,
    WmiInternalPanel,
    UsbHidMonitorVcp,   // Reserved extension point for USB HID MCCS monitors (e.g. Apple/USB-C)
    HdmiCecAdapter      // Reserved extension point for documented HDMI-CEC adapters
};

struct MonitorDbEntry {
    std::wstring manufacturerCode;
    std::wstring modelPrefix;
    std::wstring notes;
    bool         hasPortTypoQuirk = false;
    bool         ignoreGetMonitorCapsFailure = true;
};

// Look up verified manufacturer/model quirks from built-in DB (+ optional local monitor_db.ini).
bool LookupMonitorDbQuirks(const std::wstring& mfgCode, const std::wstring& model, MonitorDbEntry& out);

// Look up verified manufacturer-specific discrete labels (e.g. AOC 0xDC gaming/picture modes).
std::wstring LookupMonitorDbValueLabel(const std::wstring& mfgCode, uint8_t vcpCode, uint32_t value);

} // namespace bm
