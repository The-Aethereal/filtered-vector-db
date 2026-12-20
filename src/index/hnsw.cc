// HNSW (Malkov & Yashunin, arXiv:1603.09320). Day 3: layout, stateless levels, search_layer.
// Day 4: insert with simple selection. Heuristic selection (Day 5), filters and save/load (Day 8)
// come later.
#include "index/hnsw.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <queue>

#include "core/rng.h"

namespace vecdb {

int hnsw_level_from_hash(uint64_t x, uint32_t M) {
  const double u = static_cast<double>((x >> 11) + 1) * 0x1p-53;  // in (0, 1]: ln(0) can't happen
  const double mL = 1.0 / std::log(static_cast<double>(M));
  const int l = static_cast<int>(std::floor(-std::log(u) * mL));
  return std::min(l, kMaxLevel);
}

int hnsw_level(uint64_t seed, NodeId node, uint32_t M) {
  return hnsw_level_from_hash(splitmix64(seed ^ node), M);
}

HnswIndex::HnswIndex(uint32_t dim, HnswParams p, DistFn dist, size_t capacity)
    : dim_(dim), p_(p), dist_(dist) {
  vecs_.reserve(capacity * dim);
  levels_.reserve(capacity);
  level0_.reserve(capacity * (1 + p_.M0));
  upper_.reserve(capacity);
}

HnswIndex::~HnswIndex() = default;

NodeId HnswIndex::add_node(const float* v) {
  const auto id = static_cast<NodeId>(n_);
  const int lvl = hnsw_level(p_.seed, id, p_.M);
  vecs_.insert(vecs_.end(), v, v + dim_);
  levels_.push_back(static_cast<uint8_t>(lvl));
  level0_.resize(level0_.size() + 1 + p_.M0, 0);
  upper_.emplace_back(static_cast<size_t>(lvl) * (1 + p_.M), 0u);
  ++n_;
  return id;
}

void HnswIndex::set_neighbors(NodeId id, int level, std::span<const NodeId> ids) {
  const uint32_t cap = max_degree(level);
  const size_t cnt = std::min<size_t>(ids.size(), cap);
  uint32_t* slot = level == 0 ? list0(id) : upper_[id].data() + size_t(level - 1) * (1 + p_.M);
  slot[0] = static_cast<uint32_t>(cnt);
  std::copy_n(ids.begin(), cnt, slot + 1);
  std::fill(slot + 1 + cnt, slot + 1 + cap,
            0u);  // unused slots stay zero (byte-identical snapshots)
}

void HnswIndex::set_entry_point(NodeId ep, int max_level) {
  entry_ = ep;
  max_level_ = max_level;
}

const float* HnswIndex::vector(NodeId id) const { return vecs_.data() + size_t{id} * dim_; }
size_t HnswIndex::size() const { return n_; }
int HnswIndex::level(NodeId id) const { return levels_[id]; }
NodeId HnswIndex::entry_point() const { return entry_; }
int HnswIndex::max_level() const { return max_level_; }

std::span<const NodeId> HnswIndex::neighbors(NodeId id, int level) const {
  const uint32_t* slot =
      level == 0 ? list0(id) : upper_[id].data() + size_t(level - 1) * (1 + p_.M);
  return {slot + 1, slot[0]};
}

std::vector<Neighbor> HnswIndex::search_layer(const float* q, std::span<const Neighbor> entry,
                                              size_t ef, int level, SearchStats* st) const {
  auto vis = visited_.acquire();
  vis->reset(n_);
  // candidates: min-heap (closest on top); results: max-heap of the best ef (worst on top).
  std::priority_queue<Neighbor, std::vector<Neighbor>, std::greater<>> cand;
  std::priority_queue<Neighbor> best;
  for (const auto& e : entry) {
    if (vis->visited(e.id)) continue;
    vis->mark(e.id);
    cand.push(e);
    best.push(e);
    if (best.size() > ef) best.pop();
  }
  uint64_t dcs = 0, hops = 0, seen = entry.size();
  while (!cand.empty()) {
    const Neighbor c = cand.top();
    // Stop: the closest unexpanded candidate is worse than the worst kept result.
    if (best.size() >= ef && best.top() < c) break;
    cand.pop();
    ++hops;
    for (NodeId nb : neighbors(c.id, level)) {
      if (vis->visited(nb)) continue;
      vis->mark(nb);
      ++seen;
      const Neighbor x{nb, dist_(q, vector(nb), dim_)};
      ++dcs;
      if (best.size() < ef || x < best.top()) {
        cand.push(x);
        best.push(x);
        if (best.size() > ef) best.pop();
      }
    }
  }
  visited_.release(std::move(vis));
  if (st) {
    st->dist_comps += dcs;
    st->hops += hops;
    st->visited += seen;
  }
  std::vector<Neighbor> out(best.size());
  for (size_t i = out.size(); i-- > 0;) {
    out[i] = best.top();
    best.pop();
  }
  return out;
}

// Algorithm 1 with simple selection (keep the M nearest). Day 5 swaps in the heuristic (Alg. 4).
NodeId HnswIndex::insert(const float* v) {
  const NodeId id = add_node(v);
  const int lvl = level(id);
  if (max_level_ < 0) {  // first node
    set_entry_point(id, lvl);
    return id;
  }
  const float* q = vector(id);
  std::vector<Neighbor> eps{{entry_, dist_(q, vector(entry_), dim_)}};
  // Greedy descent (ef = 1) through the layers above the new node's level.
  for (int l = max_level_; l > lvl; --l) eps = search_layer(q, eps, 1, l);

  std::vector<NodeId> ids;
  for (int l = std::min(lvl, max_level_); l >= 0; --l) {
    auto w = search_layer(q, eps, p_.ef_construction, l);  // sorted nearest first, ties by id
    // Simple selection: the M nearest (a new node links to M on every level, also level 0).
    const size_t m = std::min<size_t>(w.size(), p_.M);
    ids.clear();
    for (size_t i = 0; i < m; ++i) ids.push_back(w[i].id);
    set_neighbors(id, l, ids);
    for (NodeId nb : ids) add_backlink(nb, id, l);
    eps = std::move(w);
  }
  if (lvl > max_level_) set_entry_point(id, lvl);
  return id;
}

// Adds `id` to nb's list at `level`; if the list is full, keeps the max_degree nearest to nb
// (simple selection) and set_neighbors re-zeroes the freed slots.
void HnswIndex::add_backlink(NodeId nb, NodeId id, int level) {
  const auto cur = neighbors(nb, level);
  const uint32_t cap = max_degree(level);
  std::vector<NodeId> ids(cur.begin(), cur.end());
  if (std::find(ids.begin(), ids.end(), id) != ids.end()) return;
  ids.push_back(id);
  if (ids.size() > cap) {
    const float* base = vector(nb);
    std::vector<Neighbor> c;
    c.reserve(ids.size());
    for (NodeId x : ids) c.push_back({x, dist_(base, vector(x), dim_)});
    std::sort(c.begin(), c.end());
    ids.resize(cap);
    for (size_t i = 0; i < cap; ++i) ids[i] = c[i].id;
  }
  set_neighbors(nb, level, ids);
}

// ---- still stubs ----
void HnswIndex::save(SectionWriter&) const {}  // Day 8
Result<std::unique_ptr<HnswIndex>> HnswIndex::load(SectionReader&) {
  return Status::NotImplemented("HnswIndex::load");
}

}  // namespace vecdb
