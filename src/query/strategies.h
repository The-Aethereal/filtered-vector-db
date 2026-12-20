// The four filter strategies behind one signature (Day 8). Strategy is the enum from vecdb/db.h
// (Auto: Planner::Plan picks one of the four from |S|/n and the mean level-0 degree).
#pragma once

#include <cstdint>
#include <vector>

#include "core/types.h"
#include "index/hnsw.h"
#include "index/search_stats.h"
#include "query/planner.h"
#include "roaring/roaring.hh"
#include "vecdb/db.h"

namespace vecdb {

// Returns min(k, |passing|) results, nearest first (ties by NodeId). `passing` holds NodeIds.
// Post uses ef' = min(2048, max(ef, alpha*k/s)), s = |S| / n. Permissive stops after `budget` dist
// comps (0 = 2 * |S|) and sets st->budget_hit. If Post / Strict / Permissive return fewer than
// min(k, |S|) results, the search falls back to Pre and sets st->fallback.
std::vector<Neighbor> search_filtered(Strategy s, const HnswIndex& idx, const float* q, size_t k,
                                      size_t ef, const roaring::Roaring& passing,
                                      SearchStats* st = nullptr, double alpha = 2.0,
                                      uint64_t budget = 0, PlanDecision* plan = nullptr);

}  // namespace vecdb
