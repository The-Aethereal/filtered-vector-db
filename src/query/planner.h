// Query planner v2 (Days 14–15), calibrated on the Day 13 SIFT100k sweep (results/day13). Inputs:
// |S| (exact, from the bitmap), n, the mean level-0 degree d, and optionally local_s, the passing
// share near the query from the zero-DC local probe (query/local_probe.h). Rules, in order:
//   |S| <= max(k, ef*d)                       -> Pre   (a graph walk costs ~ef*d DCs anyway)
//   s >= post_min_s (search_filtered skips the probe here; Post falls back to Pre if starved)
//                                              -> Post  (most neighbours pass)
//   local_s < anti_ratio * s   (anti-corr.)    -> Pre   (the graph near q has no passing nodes)
//   s_eff * d >= strict_min_sd                 -> TraverseStrict (s_eff = local_s if probed, else
//   s) |S| <= pre_scan_factor * ef * d            -> Pre   (a sequential scan is ~3.5x cheaper per
//                                                        vector than random graph DCs)
//   s >= post_fallback_s                       -> Post
//   otherwise                                  -> TraversePermissive, budget |S|/2, Pre fallback
// Measured why (SIFT100k, ef=100, d=19.75): v1 (global s only) chose permissive at indep s=10%
// (3.9x slower than Pre), corr s=1% (2.5x) and anti s=1–10% (8–10x).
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
  double post_min_s = 0.3;       // Post when s >= this (and the neighbourhood agrees)
  double anti_ratio = 0.25;      // local_s < anti_ratio * s => anti-correlated => Pre
  double strict_min_sd = 4.0;    // Strict when s_eff * mean_degree >= this
  double pre_scan_factor = 6.0;  // Pre when |S| <= pre_scan_factor * ef * mean_degree
  double post_fallback_s = 0.2;  // below strict: Post when s >= this, else Permissive
  double alpha = 2.0;            // Post over-fetch factor (matches search_filtered)
};

class Planner {
 public:
  explicit Planner(double mean_degree, PlannerConfig cfg = {}) : d_(mean_degree), cfg_(cfg) {}
  // Exact mean level-0 degree (one pass over the index; call once, not per query).
  static double MeanDegree(const HnswIndex& idx);
  // Mean over at most `max_nodes` evenly spaced nodes (cheap, for callers without a Planner).
  static double MeanDegreeSampled(const HnswIndex& idx, size_t max_nodes = 1024);

  // local_s < 0: not probed (global s is used for s_eff; the anti-correlation rule is skipped).
  PlanDecision Plan(size_t card, size_t n, size_t k, size_t ef, double local_s = -1.0) const;
  // True if Plan() would pick Pre without needing a probe (|S| <= max(k, ef*d)).
  bool PreWithoutProbe(size_t card, size_t k, size_t ef) const;
  double mean_degree() const { return d_; }

 private:
  double d_;
  PlannerConfig cfg_;
};

}  // namespace vecdb
