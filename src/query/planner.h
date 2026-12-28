// Query planner. Inputs: |S| (exact, from the bitmap), n, the mean level-0 degree d, and optionally
// local_s, the passing share near the query from the zero-DC local probe (query/local_probe.h).
// With walk = ef * d, the distance computations (DCs) of a graph search. Rules, in order:
//   |S| <= max(k, walk)                              -> Pre: a graph walk costs that much anyway
//   s >= 0.3                                         -> Post: most neighbours pass
//   local_s < s / 4                                  -> Pre: nothing passes near the query
//   local_s * d >= 4 and local_s >= 2 s              -> Strict: matches are dense near the query
//   s >= 0.15 and |S| > 3.5 x the DCs of Post        -> Post
//   |S| <= 6 walk                                    -> Pre
//   otherwise                                        -> Permissive, budget |S| / 2, then Pre
// A scan reads vectors in order, so it is about 3.5x cheaper per vector than a graph search.
// History: v1 knew only s and was up to 10.6x slower than the best strategy on SIFT100k; v2 added
// the probe (results/day13); v3 (1.1) asks for density before Strict, which lost recall on
// overlapping clusters, and weighs Post against a scan (tools/bench_planner.cc).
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
  double post_min_s = 0.3;        // Post when s >= this (and the neighbourhood agrees)
  double anti_ratio = 0.25;       // local_s < anti_ratio * s => anti-correlated => Pre
  double strict_min_sd = 4.0;     // Strict when s_eff * mean_degree >= this
  double strict_min_ratio = 2.0;  // ... and, if probed, local_s >= this * s: denser near q
  double pre_scan_factor = 6.0;   // Pre when |S| <= pre_scan_factor * ef * mean_degree
  double post_fallback_s = 0.15;  // Post when s >= this and it costs less than a scan
  double scan_speedup = 3.5;      // a scan's vectors per second over a graph search's
  double alpha = 2.0;             // Post over-fetch factor (matches search_filtered)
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
