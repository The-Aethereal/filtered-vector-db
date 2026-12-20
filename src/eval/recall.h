// recall@k with ties matched by distance (SIFT has many equal distances).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include "core/types.h"

namespace vecdb::eval {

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

}  // namespace vecdb::eval
