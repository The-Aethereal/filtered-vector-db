// Query planner v1 (Day 14): pick a filter strategy from the exact selectivity s = |S| / n and the
// mean level-0 degree d. Rules (docs/roadmap/howto/planner.md; thresholds are config, not magic):
//   |S| == 0 or |S| <= pre_cutoff (max(pre_frac * n, k)) -> Pre   (cost |S| beats any graph walk)
//   s >= post_min_s                                         -> Post  (nearly everything passes)
//   s * d >= strict_min_sd (comfortably > 1)                -> TraverseStrict (graph stays
//   connected) otherwise                                               -> TraversePermissive,
//   budget 2 * |S|,
//                                                              Pre fallback (done in
//                                                              search_filtered)
// est_cost is a distance-computation proxy, not time: it only explains the choice.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "index/hnsw.h"
#include "vecdb/db.h"

namespace vecdb {

struct PlanDecision {
  Strategy strategy = Strategy::Pre;  // never Auto
  std::string reason;
  double s = 0;         // |S| / n
  double est_cost = 0;  // estimated distance computations
  uint64_t budget = 0;  // for permissive: max distance computations (0 = default 2 * |S|)
};

struct PlannerConfig {
  double pre_frac = 0.01;      // Pre when |S| <= pre_frac * n (and at least k)
  double post_min_s = 0.5;     // Post when s >= this
  double strict_min_sd = 4.0;  // Strict when s * mean_degree >= this
  double alpha = 2.0;          // Post over-fetch factor (matches search_filtered)
};

class Planner {
 public:
  explicit Planner(double mean_degree, PlannerConfig cfg = {}) : d_(mean_degree), cfg_(cfg) {}
  // Exact mean level-0 degree (one pass over the index; call once, not per query).
  static double MeanDegree(const HnswIndex& idx);
  // Mean over at most `max_nodes` evenly spaced nodes (cheap, for callers without a Planner).
  static double MeanDegreeSampled(const HnswIndex& idx, size_t max_nodes = 1024);

  PlanDecision Plan(size_t card, size_t n, size_t k, size_t ef) const;
  double mean_degree() const { return d_; }

 private:
  double d_;
  PlannerConfig cfg_;
};

}  // namespace vecdb
