// recall@k with ties matched by distance (SIFT has many equal distances).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <unordered_set>
#include <vector>

#include "core/types.h"

namespace vecdb::eval {

// Convention for |S| = 0 (nothing passes the filter): the correct answer is empty, so recall is
// defined as 1.0 for an empty result. A non-empty result is still reported by check_results
// as invalid_ids. Callers that average recall should also look at mean |S| (queries with
// |S| = 0 inflate the mean).
//
// found: results of one query (must pass the filter, distinct ids, exact distances).
// gt_dist: exact distances of the true top-k (nearest first). card: |S| = number of passing
// vectors. recall = |{found with dist <= kth true dist}| / min(k, |S|), capped at 1. rel_tol > 0
// for real-valued data.
inline double recall_at_k(const std::vector<Neighbor>& found, const float* gt_dist, size_t k,
                          size_t card, double rel_tol = 0.0) {
  const size_t denom = std::min(k, card);
  if (denom == 0) return 1.0;  // nothing passes: an empty answer is correct
  const double thr = static_cast<double>(gt_dist[denom - 1]);
  const double lim = thr + std::abs(thr) * rel_tol;
  size_t hits = 0;
  for (size_t i = 0; i < found.size() && i < k; ++i)
    if (static_cast<double>(found[i].dist) <= lim) ++hits;
  return static_cast<double>(std::min(hits, denom)) / static_cast<double>(denom);
}

// Strict per-query evaluation. recall_at_k only compares distances, so it cannot notice ids that
// fail the filter or repeated ids; this reports them separately (existing semantics unchanged).
struct RecallCheck {
  double recall = 1.0;       // same as recall_at_k (distance-tie-aware, 1.0 when |S| = 0)
  size_t invalid_ids = 0;    // returned ids that are out of range or not passing the filter
  size_t duplicate_ids = 0;  // returned ids that already appeared earlier in the result
  size_t short_results = 0;  // 1 if fewer than min(k, |S|) results were returned, else 0
};

// passing_mask[id] != 0 iff id passes the filter (size = number of vectors); card = |S|.
inline RecallCheck check_results(const std::vector<Neighbor>& found, const float* gt_dist, size_t k,
                                 size_t card, const std::vector<uint8_t>& passing_mask,
                                 double rel_tol = 0.0) {
  RecallCheck c;
  c.recall = recall_at_k(found, gt_dist, k, card, rel_tol);
  std::unordered_set<NodeId> seen;
  for (const Neighbor& nb : found) {
    if (static_cast<size_t>(nb.id) >= passing_mask.size() || passing_mask[nb.id] == 0)
      ++c.invalid_ids;
    if (!seen.insert(nb.id).second) ++c.duplicate_ids;
  }
  if (found.size() < std::min(k, card)) c.short_results = 1;
  return c;
}

}  // namespace vecdb::eval
