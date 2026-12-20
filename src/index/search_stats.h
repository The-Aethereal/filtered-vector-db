#pragma once

#include <cstdint>

namespace vecdb {

// Filled by every search path. dist_comps (DCs) is the hardware-independent cost metric.
struct SearchStats {
  uint64_t dist_comps = 0, hops = 0, visited = 0;
  bool budget_hit = false;
};

}  // namespace vecdb
