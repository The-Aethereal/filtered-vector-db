// HNSW index. FROZEN INTERFACE (Day 2) — implementation Days 3–5. Changing a signature needs A+B
// approval.
#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "core/types.h"
#include "distance/distance.h"
#include "index/search_stats.h"
#include "vecdb/status.h"

namespace vecdb {

class SectionWriter;  // storage/snapshot.h (the index only sees opaque sections)
class SectionReader;

enum class FilterMode { Strict, Permissive };

struct HnswParams {
  uint32_t M = 16, M0 = 32, ef_construction = 200;
  uint64_t seed = 42;
};

// level(node) = floor(-ln(u) * mL), mL = 1/ln(M), x = splitmix64(seed ^ node),
// u = ((x >> 11) + 1) * 0x1p-53, so u is in (0, 1] and ln(0) never happens.
// Stateless: live builds, WAL replay and snapshot + WAL replay give every node the same level.
int hnsw_level(uint64_t seed, NodeId node, uint32_t M);

class HnswIndex {
 public:
  HnswIndex(uint32_t dim, HnswParams p, DistFn dist, size_t capacity);
  ~HnswIndex();
  HnswIndex(const HnswIndex&) = delete;
  HnswIndex& operator=(const HnswIndex&) = delete;

  NodeId insert(const float* v);  // single writer

  // Pred: bool operator()(NodeId) const. st->budget_hit = true if max_dist_comps stopped the
  // search.
  template <class Pred>
  std::vector<Neighbor> search(const float* q, size_t k, size_t ef, const Pred& pass,
                               FilterMode mode, SearchStats* st = nullptr,
                               uint64_t max_dist_comps = UINT64_MAX) const;

  const float* vector(NodeId) const;
  size_t size() const;

  // Graph access for snapshot, diagnostics and compaction.
  std::span<const NodeId> neighbors(NodeId, int level) const;
  int level(NodeId) const;
  NodeId entry_point() const;
  int max_level() const;

  void save(SectionWriter&) const;
  static Result<std::unique_ptr<HnswIndex>> load(SectionReader&);

 private:
  uint32_t dim_;
  HnswParams p_;
  DistFn dist_;
  size_t capacity_;
};

// ---- stub (Day 3 replaces this) ----
template <class Pred>
std::vector<Neighbor> HnswIndex::search(const float*, size_t, size_t, const Pred&, FilterMode,
                                        SearchStats*, uint64_t) const {
  return {};
}

}  // namespace vecdb
