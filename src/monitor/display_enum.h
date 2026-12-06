#pragma once

#include "core/types.h"
#include <vector>

namespace bm {

// Enumerates all active connected display monitors, enriching friendly names,
// persistent device IDs, and internal-panel detection via QueryDisplayConfig.
std::vector<MonitorInfo> EnumerateDisplayMonitors();

} // namespace bm
