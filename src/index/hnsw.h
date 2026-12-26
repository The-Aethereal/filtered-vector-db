// HNSW index. FROZEN INTERFACE (Day 2) — implementation Days 3–5. Changing a signature needs A+B
// approval.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <queue>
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

// Limits a snapshot can hold: 2 <= M <= 1024, M <= M0 <= 4096, ef_construction >= 1. VecDB::Open
// and HnswIndex::load both use this, so a database that opens can always be loaded again.
Status validate_hnsw_params(const HnswParams& p);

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
  // Mean level-0 degree (sampled over <= 1024 nodes), cached; recomputed once the index has grown
  // by more than 10 % since the last computation. For the planner (Day 15): not exact, not hot.
  double mean_degree0() const;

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
  DistFn dist_fn() const { return dist_; }
  const HnswParams& params() const { return p_; }
  // Algorithm 2: beam search inside one layer from `entry` (with distances), keeping the best `ef`.
  // Returns up to ef results sorted nearest first (ties by NodeId).
  std::vector<Neighbor> search_layer(const float* q, std::span<const Neighbor> entry, size_t ef,
                                     int level, SearchStats* st = nullptr) const;

 private:
  template <class Pred>
  std::vector<Neighbor> search_level0_filtered(const float* q, Neighbor ep, size_t k, size_t ef,
                                               const Pred& pass, FilterMode mode, SearchStats* st,
                                               uint64_t max_dist_comps) const;
  void add_backlink(NodeId nb, NodeId id, int level);  // Day 4: back-link + shrink
  std::vector<NodeId> select_heuristic(std::span<const Neighbor> cand, size_t m) const;  // Alg. 4
  const uint32_t* list0(NodeId id) const { return level0_.data() + size_t{id} * (1 + p_.M0); }
  uint32_t* list0(NodeId id) { return level0_.data() + size_t{id} * (1 + p_.M0); }

  // Software prefetch (Day 11). Pure hints: no effect on results or visit order.
  static constexpr size_t kPrefetchAhead = 4;  // neighbour vectors fetched ahead of use
  static void prefetch(const void* p) {
#if defined(__GNUC__) || defined(__clang__)
    __builtin_prefetch(p, 0, 3);
#else
    (void)p;
#endif
  }
  // First cache lines of a vector (capped at 4 lines = 256 bytes; the HW prefetcher follows on).
  void prefetch_vector(NodeId id) const {
    const char* p = reinterpret_cast<const char*>(vector(id));
    const size_t bytes = size_t{dim_} * sizeof(float);
    for (size_t off = 0; off < bytes && off < 256; off += 64) prefetch(p + off);
  }
  // Neighbour list of `id` at `level` (count + ids; first line only).
  void prefetch_list(NodeId id, int level) const {
    if (level == 0) {
      prefetch(list0(id));
    } else if (level <= levels_[id]) {
      prefetch(upper_[id].data() + size_t(level - 1) * (1 + p_.M));
    }
  }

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
  mutable std::atomic<double> mean_deg0_{0.0};
  mutable std::atomic<size_t> mean_deg0_n_{0};
};

// Greedy descent through the upper layers (ef = 1, unfiltered), then a filtered level-0 search.
// Strict: only neighbours that pass are visited (the level-0 entry is expanded even if it fails);
// no distance is spent on failing nodes. Permissive: every neighbour is visited and expanded, only
// passing nodes enter the result set. Both stop when the result set holds ef passing nodes and the
// closest unexpanded candidate is farther than the worst of them, or when max_dist_comps (counted
// over this whole search) is reached (st->budget_hit). A failing node is never returned.
template <class Pred>
std::vector<Neighbor> HnswIndex::search(const float* q, size_t k, size_t ef, const Pred& pass,
                                        FilterMode mode, SearchStats* st,
                                        uint64_t max_dist_comps) const {
  if (max_level_ < 0 || k == 0) return {};
  SearchStats local;  // this search's own counters (the budget is per search)
  Neighbor ep{entry_, dist_(q, vector(entry_), dim_)};
  local.dist_comps = 1;
  for (int l = max_level_; l > 0; --l) {
    auto r = search_layer(q, std::span<const Neighbor>(&ep, 1), 1, l, &local);
    ep = r.front();
  }
  auto out = search_level0_filtered(q, ep, k, std::max(ef, k), pass, mode, &local, max_dist_comps);
  if (st) {
    st->dist_comps += local.dist_comps;
    st->hops += local.hops;
    st->visited += local.visited;
    st->budget_hit = st->budget_hit || local.budget_hit;
  }
  return out;
}

template <class Pred>
std::vector<Neighbor> HnswIndex::search_level0_filtered(const float* q, Neighbor ep, size_t k,
                                                        size_t ef, const Pred& pass,
                                                        FilterMode mode, SearchStats* st,
                                                        uint64_t max_dist_comps) const {
  const bool strict = mode == FilterMode::Strict;
  auto vis = visited_.acquire();
  vis->reset(n_);
  // cand: min-heap of nodes to expand (passing or not); best: max-heap of the ef best PASSING
  // nodes.
  std::priority_queue<Neighbor, std::vector<Neighbor>, std::greater<>> cand;
  std::priority_queue<Neighbor> best;
  vis->mark(ep.id);
  ++st->visited;
  cand.push(ep);
  if (pass(ep.id)) best.push(ep);
  bool stop = false;
  while (!cand.empty() && !stop) {
    const Neighbor c = cand.top();
    if (best.size() >= ef && best.top() < c) break;
    cand.pop();
    ++st->hops;
    if (!cand.empty()) prefetch_list(cand.top().id, 0);  // likely the next one expanded
    const auto nbrs = neighbors(c.id, 0);
    for (size_t i = 0; i < std::min(kPrefetchAhead, nbrs.size()); ++i)
      if (!vis->visited(nbrs[i])) prefetch_vector(nbrs[i]);
    for (size_t i = 0; i < nbrs.size(); ++i) {
      if (i + kPrefetchAhead < nbrs.size() && !vis->visited(nbrs[i + kPrefetchAhead]))
        prefetch_vector(nbrs[i + kPrefetchAhead]);
      const NodeId nb = nbrs[i];
      if (vis->visited(nb)) continue;
      vis->mark(nb);
      ++st->visited;
      const bool ok = pass(nb);
      if (strict && !ok) continue;
      if (st->dist_comps >= max_dist_comps) {
        st->budget_hit = true;
        stop = true;
        break;
      }
      const Neighbor x{nb, dist_(q, vector(nb), dim_)};
      ++st->dist_comps;
      if (best.size() < ef || x < best.top()) {
        cand.push(x);
        if (ok) {
          best.push(x);
          if (best.size() > ef) best.pop();
        }
      }
    }
  }
  visited_.release(std::move(vis));
  while (best.size() > k) best.pop();
  std::vector<Neighbor> out(best.size());
  for (size_t i = out.size(); i-- > 0;) {
    out[i] = best.top();
    best.pop();
  }
  return out;
}

}  // namespace vecdb
