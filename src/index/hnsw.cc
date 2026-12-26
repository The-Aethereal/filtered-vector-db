// HNSW (Malkov & Yashunin, arXiv:1603.09320). Day 3: layout, stateless levels, search_layer.
// Day 4: insert. Day 5: heuristic neighbour selection (Alg. 4) for connect and shrink. Day 8:
// save/load.
#include "index/hnsw.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <queue>

#include "core/bytes.h"
#include "core/rng.h"
#include "storage/section_ids.h"
#include "storage/snapshot.h"

namespace vecdb {

Status validate_hnsw_params(const HnswParams& p) {
  if (p.M < 2 || p.M > 1024) return Status::InvalidArgument("HNSW M must be in 2..1024");
  if (p.M0 < p.M || p.M0 > 4096) return Status::InvalidArgument("HNSW M0 must be in M..4096");
  if (p.ef_construction < 1) return Status::InvalidArgument("HNSW ef_construction must be >= 1");
  return Status::OK();
}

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
double HnswIndex::mean_degree0() const {
  const size_t n = n_;
  const size_t at = mean_deg0_n_.load(std::memory_order_acquire);
  if (n == 0) return 0.0;
  if (at != 0 && n <= at + at / 10) return mean_deg0_.load(std::memory_order_relaxed);
  const size_t cnt = std::min<size_t>(n, 1024);
  double sum = 0;
  for (size_t i = 0; i < cnt; ++i)
    sum += static_cast<double>(neighbors(static_cast<NodeId>(i * n / cnt), 0).size());
  const double d = sum / static_cast<double>(cnt);
  mean_deg0_.store(d, std::memory_order_relaxed);  // benign race: any thread stores a valid value
  mean_deg0_n_.store(n, std::memory_order_release);
  return d;
}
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
    if (!cand.empty()) prefetch_list(cand.top().id, level);  // likely the next one expanded
    const auto nbrs = neighbors(c.id, level);
    for (size_t i = 0; i < std::min(kPrefetchAhead, nbrs.size()); ++i)
      if (!vis->visited(nbrs[i])) prefetch_vector(nbrs[i]);
    for (size_t i = 0; i < nbrs.size(); ++i) {
      if (i + kPrefetchAhead < nbrs.size() && !vis->visited(nbrs[i + kPrefetchAhead]))
        prefetch_vector(nbrs[i + kPrefetchAhead]);
      const NodeId nb = nbrs[i];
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

// Algorithm 4 (as in hnswlib, without extendCandidates / keepPrunedConnections). `cand` is sorted
// nearest-first (ties by NodeId) by distance to the base point. A candidate is kept only if it is
// closer to the base than to every neighbour already kept ("can't already reach it through a
// friend"); this keeps long edges between clusters. Fewer than m candidates: keep them all.
std::vector<NodeId> HnswIndex::select_heuristic(std::span<const Neighbor> cand, size_t m) const {
  std::vector<NodeId> out;
  if (cand.size() <= m) {
    for (const auto& c : cand) out.push_back(c.id);
    return out;
  }
  for (const auto& c : cand) {
    if (out.size() == m) break;
    const float* cv = vector(c.id);
    bool good = true;
    for (NodeId r : out) {
      if (dist_(cv, vector(r), dim_) < c.dist) {
        good = false;
        break;
      }
    }
    if (good) out.push_back(c.id);
  }
  return out;
}

// Algorithm 1: a new node links to M neighbours (heuristic) on every level, also level 0.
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
    ids = select_heuristic(w, p_.M);
    set_neighbors(id, l, ids);
    for (NodeId nb : ids) add_backlink(nb, id, l);
    eps = std::move(w);
  }
  if (lvl > max_level_) set_entry_point(id, lvl);
  return id;
}

// Adds `id` to nb's list at `level`; if the list overflows, shrinks it with the heuristic (not
// simple selection: a common bug) and set_neighbors re-zeroes the freed slots.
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
    ids = select_heuristic(c, cap);
  }
  set_neighbors(nb, level, ids);
}

// ---- snapshot (docs/snapshot_format.md; section ids in storage/section_ids.h) ----
// Output depends only on the index contents: every array is written as it is in memory, unused
// neighbour slots are zero (set_neighbors zero-fills them), no padding, no timestamps.
void HnswIndex::save(SectionWriter& w) const {
  ByteWriter m;
  m.u32(dim_);
  m.u32(p_.M);
  m.u32(p_.M0);
  m.u32(p_.ef_construction);
  m.u64(p_.seed);
  m.u64(n_);
  m.u32(entry_);
  m.u32(static_cast<uint32_t>(max_level_));  // -1 (empty) is stored as 0xFFFFFFFF
  w.add(kSecHnswMeta, m.view());
  w.add(kSecHnswLevels, std::as_bytes(std::span<const uint8_t>(levels_)));
  w.add(kSecHnswLevel0, std::as_bytes(std::span<const uint32_t>(level0_)));

  std::vector<uint64_t> offsets;  // in u32 units, offsets[i+1]-offsets[i] = level(i) * (1 + M)
  std::vector<uint32_t> flat;
  offsets.reserve(n_ + 1);
  offsets.push_back(0);
  for (const auto& u : upper_) {
    flat.insert(flat.end(), u.begin(), u.end());
    offsets.push_back(flat.size());
  }
  w.add(kSecHnswUpperOffsets, std::as_bytes(std::span<const uint64_t>(offsets)));
  w.add(kSecHnswUpper, std::as_bytes(std::span<const uint32_t>(flat)));
  w.add(kSecHnswVectors, std::as_bytes(std::span<const float>(vecs_.data(), vecs_.size())));
}

Result<std::unique_ptr<HnswIndex>> HnswIndex::load(SectionReader& r) {
  return load(r, l2_sq(detect_simd()));
}

Result<std::unique_ptr<HnswIndex>> HnswIndex::load(SectionReader& r, DistFn dist) {
  const auto bad = [](const std::string& m) { return Status::Corruption("hnsw snapshot: " + m); };
  for (uint32_t id : {kSecHnswMeta, kSecHnswLevels, kSecHnswLevel0, kSecHnswUpperOffsets,
                      kSecHnswUpper, kSecHnswVectors})
    if (!r.has(id)) return Status::NotFound("hnsw snapshot: missing section " + std::to_string(id));

  std::vector<std::byte> mb(r.size(kSecHnswMeta));
  Status s = r.read(kSecHnswMeta, mb);
  if (!s.ok()) return s;
  ByteReader m(mb);
  const uint32_t dim = m.u32();
  HnswParams p;
  p.M = m.u32();
  p.M0 = m.u32();
  p.ef_construction = m.u32();
  p.seed = m.u64();
  const uint64_t n = m.u64();
  const NodeId entry = m.u32();
  const int max_level = static_cast<int32_t>(m.u32());
  if (!m.done()) return bad("bad meta section");
  if (dim == 0 || dim > (1u << 16) || !validate_hnsw_params(p).ok() || n > UINT32_MAX ||
      max_level < -1 || max_level > kMaxLevel || (n == 0) != (max_level == -1) ||
      (n > 0 && entry >= n))
    return bad("implausible parameters");

  // Check every section size against the meta before allocating anything.
  const uint64_t stride = 1 + uint64_t{p.M0}, ustride = 1 + uint64_t{p.M};
  if (r.size(kSecHnswLevels) != n || r.size(kSecHnswLevel0) != n * stride * 4 ||
      r.size(kSecHnswUpperOffsets) != (n + 1) * 8 || r.size(kSecHnswVectors) != n * dim * 4 ||
      r.size(kSecHnswUpper) % 4 != 0)
    return bad("section sizes do not match meta");

  // Sections are read in ascending id order = file order. The vectors go straight into the
  // aligned vecs_ storage. Spare capacity is only reserved (not touched), so Insert() right after
  // load doesn't reallocate the big arrays.
  const size_t cap = static_cast<size_t>(n + n / 4 + 1024);
  auto idx = std::make_unique<HnswIndex>(dim, p, dist, cap);
  idx->n_ = static_cast<size_t>(n);
  idx->entry_ = entry;
  idx->max_level_ = max_level;

  idx->levels_.resize(n);
  s = r.read(kSecHnswLevels, std::as_writable_bytes(std::span<uint8_t>(idx->levels_)));
  if (!s.ok()) return s;
  idx->level0_.resize(n * stride);
  s = r.read(kSecHnswLevel0, std::as_writable_bytes(std::span<uint32_t>(idx->level0_)));
  if (!s.ok()) return s;
  std::vector<uint64_t> offsets(n + 1);
  s = r.read(kSecHnswUpperOffsets, std::as_writable_bytes(std::span<uint64_t>(offsets)));
  if (!s.ok()) return s;
  std::vector<uint32_t> flat(r.size(kSecHnswUpper) / 4);
  s = r.read(kSecHnswUpper, std::as_writable_bytes(std::span<uint32_t>(flat)));
  if (!s.ok()) return s;
  idx->vecs_.resize(n * dim);
  s = r.read(kSecHnswVectors, std::as_writable_bytes(std::span<float>(idx->vecs_)));
  if (!s.ok()) return s;

  // Structural checks (the CRCs only prove the bytes are what was written).
  if (offsets[0] != 0 || offsets[n] != flat.size()) return bad("bad upper offsets");
  idx->upper_.resize(n);
  for (uint64_t i = 0; i < n; ++i) {
    if (idx->levels_[i] > kMaxLevel || static_cast<int>(idx->levels_[i]) > max_level)
      return bad("level out of range");
    if (offsets[i + 1] < offsets[i] || offsets[i + 1] - offsets[i] != idx->levels_[i] * ustride)
      return bad("upper offsets do not match levels");
    idx->upper_[i].assign(flat.begin() + static_cast<std::ptrdiff_t>(offsets[i]),
                          flat.begin() + static_cast<std::ptrdiff_t>(offsets[i + 1]));
  }
  if (n > 0 && idx->levels_[entry] != max_level) return bad("entry point level != max_level");
  // A neighbour at level L must itself have level >= L, or neighbors(nb, L) reads out of range.
  const auto list_ok = [&](const uint32_t* slot, uint32_t cap_deg, uint32_t level) {
    if (slot[0] > cap_deg) return false;
    for (uint32_t k = 1; k <= slot[0]; ++k)
      if (slot[k] >= n || idx->levels_[slot[k]] < level) return false;
    return true;
  };
  for (uint64_t i = 0; i < n; ++i) {
    if (!list_ok(idx->level0_.data() + i * stride, p.M0, 0)) return bad("bad level-0 list");
    for (uint32_t l = 0; l < idx->levels_[i]; ++l)
      if (!list_ok(idx->upper_[i].data() + l * ustride, p.M, l + 1)) return bad("bad upper list");
  }
  return idx;
}

}  // namespace vecdb
