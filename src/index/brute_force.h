// Exact k-NN by scanning every vector. The reference everything else is checked against.
#pragma once

#include <algorithm>
#include <cstdint>
#include <queue>
#include <vector>

#include "core/types.h"
#include "distance/distance.h"
#include "index/search_stats.h"

namespace vecdb {

class BruteForce {
 public:
  // data: n row-major vectors of `dim` floats; not owned, must outlive this object.
  BruteForce(const float* data, size_t n, uint32_t dim, DistFn dist)
      : data_(data), n_(n), dim_(dim), dist_(dist) {}

  // Top-k passing vectors, nearest first (ties by NodeId). Returns min(k, |passing|) results.
  // Pred: bool operator()(NodeId) const.
  template <class Pred>
  std::vector<Neighbor> search(const float* q, size_t k, const Pred& pass,
                               SearchStats* st = nullptr) const {
    std::priority_queue<Neighbor> heap;  // max-heap: worst kept result on top
    uint64_t dcs = 0;
    for (size_t i = 0; i < n_; ++i) {
      const auto id = static_cast<NodeId>(i);
      if (!pass(id)) continue;
      const Neighbor nb{id, dist_(q, data_ + i * dim_, dim_)};
      ++dcs;
      if (heap.size() < k) {
        heap.push(nb);
      } else if (k > 0 && nb < heap.top()) {
        heap.pop();
        heap.push(nb);
      }
    }
    std::vector<Neighbor> out(heap.size());
    for (size_t i = out.size(); i-- > 0;) {
      out[i] = heap.top();
      heap.pop();
    }
    if (st) st->dist_comps += dcs;
    return out;
  }

  std::vector<Neighbor> search(const float* q, size_t k, SearchStats* st = nullptr) const {
    return search(q, k, [](NodeId) { return true; }, st);
  }

 private:
  const float* data_;
  size_t n_;
  uint32_t dim_;
  DistFn dist_;
};

}  // namespace vecdb
