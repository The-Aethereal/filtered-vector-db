// Planner v2 local probe (Day 15 A). Zero extra distance computations: the only DCs are the shared
// unfiltered upper-layer descent every traversal does anyway (reported separately). After it, the
// level-0 entry's 1- and 2-hop neighbourhood is checked against the filter with bit tests only
// (<= M0 + M0^2 tests) to estimate the selectivity near the query. This catches correlated and
// anti-correlated filters, where the global s = |S| / n misleads.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/types.h"
#include "index/hnsw.h"
#include "roaring/roaring.hh"
#include "vecdb/db.h"

namespace vecdb {

struct LocalProbe {
  NodeId entry = 0;      // level-0 entry reached by the upper-layer descent
  uint32_t checked = 0;  // distinct nodes tested (entry + 1-hop + 2-hop)
  uint32_t passing = 0;  // of those, how many pass the filter
  uint32_t hop1 = 0, hop1_passing = 0;
  uint32_t hop2 = 0, hop2_passing = 0;  // distinct 2-hop nodes not already counted
  uint64_t descent_dist_comps = 0;      // shared with the real search; the probe itself adds 0
  double local_s = 0.0;                 // passing / checked (0 if the index is empty)
};

// Descends the upper layers (ef = 1, unfiltered) to the level-0 entry, then probes `hops` (1 or 2;
// other values are clamped) hops of its level-0 neighbourhood with `passing.contains` only.
LocalProbe probe_local(const HnswIndex& idx, const float* q, const roaring::Roaring& passing,
                       size_t hops = 2);

// Same, from an entry the caller already found (no descent at all: descent_dist_comps = 0).
LocalProbe probe_local_from(const HnswIndex& idx, NodeId entry, const roaring::Roaring& passing,
                            size_t hops = 2);

}  // namespace vecdb
