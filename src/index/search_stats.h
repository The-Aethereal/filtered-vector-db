#pragma once

#include <cstdint>

#include "vecdb/strategy.h"

namespace vecdb {

// Filled by every search path. dist_comps (DCs) is the hardware-independent cost metric.
struct SearchStats {
  uint64_t dist_comps = 0, hops = 0, visited = 0;
  uint64_t passing = 0;  // live vectors that pass the filter (exact); set by VecDB::Search
  bool budget_hit = false;
  // The strategy that ran: the planner's choice when Auto was requested. Stays Auto when nothing
  // ran (no vector passes the filter). With `fallback` set, Pre produced the final results.
  Strategy strategy = Strategy::Auto;
  bool fallback = false;  // Pre-filter used instead: too few results, or permissive hit its budget
};

}  // namespace vecdb
