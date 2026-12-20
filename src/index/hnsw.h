// HNSW index. FROZEN INTERFACE (Day 2) — implementation Days 3–5. Changing a signature needs A+B
// approval.
#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "core/aligned.h"
#include "core/types.h"
#include "distance/distance.h"
#include "index/search_stats.h"
#include "index/visited_pool.h"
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
int hnsw_level_from_hash(uint64_t x, uint32_t M);  // the mapping above, for tests
constexpr int kMaxLevel = 16;                      // levels are capped here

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
  // A snapshot can't hold a function pointer: load(r) uses l2_sq(detect_simd()); pass a DistFn to
  // choose another metric / kernel.
  static Result<std::unique_ptr<HnswIndex>> load(SectionReader&);
  static Result<std::unique_ptr<HnswIndex>> load(SectionReader&, DistFn);

  // ---- Lower-level building blocks (Day 3). Used by insert (Day 4), tests, snapshot load,
  // graph_diag. Appends a vector with its hash-derived level and empty, zeroed neighbor lists. No
  // links.
  NodeId add_node(const float* v);
  // Overwrites node's neighbor list at `level` (at most max_degree(level) ids); unused slots
  // zeroed.
  void set_neighbors(NodeId, int level, std::span<const NodeId> ids);
  void set_entry_point(NodeId ep, int max_level);
  uint32_t max_degree(int level) const { return level == 0 ? p_.M0 : p_.M; }
  uint32_t dim() const { return dim_; }
  const HnswParams& params() const { return p_; }
  // Algorithm 2: beam search inside one layer from `entry` (with distances), keeping the best `ef`.
  // Returns up to ef results sorted nearest first (ties by NodeId).
  std::vector<Neighbor> search_layer(const float* q, std::span<const Neighbor> entry, size_t ef,
                                     int level, SearchStats* st = nullptr) const;

 private:
  void add_backlink(NodeId nb, NodeId id, int level);  // Day 4: back-link + shrink
  std::vector<NodeId> select_heuristic(std::span<const Neighbor> cand, size_t m) const;  // Alg. 4
  const uint32_t* list0(NodeId id) const { return level0_.data() + size_t{id} * (1 + p_.M0); }
  uint32_t* list0(NodeId id) { return level0_.data() + size_t{id} * (1 + p_.M0); }

  uint32_t dim_;
  HnswParams p_;
  DistFn dist_;
  size_t n_ = 0;
  std::vector<float, AlignedAllocator<float>> vecs_;  // n x dim, row-major
  std::vector<uint8_t> levels_;                       // level of each node
  std::vector<uint32_t> level0_;                      // n x (1 + M0): count, then ids; zero-filled
  std::vector<std::vector<uint32_t>> upper_;          // per node: levels 1..L, each (1 + M) slots
  NodeId entry_ = 0;
  int max_level_ = -1;  // -1 = empty index
  mutable VisitedPool visited_;
};

// Day 3 version: greedy descent through the upper layers (ef = 1), then an unfiltered level-0
// search_layer with max(ef, k), keeping the first k passing results. Filter modes (strict /
// permissive) and the DC budget arrive on Day 8.
template <class Pred>
std::vector<Neighbor> HnswIndex::search(const float* q, size_t k, size_t ef, const Pred& pass,
                                        FilterMode, SearchStats* st, uint64_t) const {
  if (max_level_ < 0 || k == 0) return {};
  Neighbor ep{entry_, dist_(q, vector(entry_), dim_)};
  if (st) ++st->dist_comps;
  for (int l = max_level_; l > 0; --l) {
    auto r = search_layer(q, std::span<const Neighbor>(&ep, 1), 1, l, st);
    ep = r.front();
  }
  auto r = search_layer(q, std::span<const Neighbor>(&ep, 1), std::max(ef, k), 0, st);
  std::vector<Neighbor> out;
  for (const auto& nb : r) {
    if (out.size() == k) break;
    if (pass(nb.id)) out.push_back(nb);
  }
  return out;
}

}  // namespace vecdb
