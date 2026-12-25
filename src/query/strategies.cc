#include "query/strategies.h"

#include <algorithm>
#include <cmath>
#include <queue>

#include "query/local_probe.h"

namespace vecdb {

namespace {

// Plain bitset, built once per query: the cheapest predicate for graph traversal. Built with
// roaring_bitmap_to_bitset, which converts whole containers (run -> fill, bitset -> memcpy). The
// old element-by-element loop cost O(|S|): ~4 ms/query at s = 100% on SIFT1M, more than the search.
class Bitset {
 public:
  explicit Bitset(const roaring::Roaring& r) : b_(roaring::api::bitset_create()) {
    if (b_ == nullptr || !roaring::api::roaring_bitmap_to_bitset(&r.roaring, b_)) ok_ = false;
  }
  ~Bitset() { roaring::api::bitset_free(b_); }
  Bitset(const Bitset&) = delete;
  Bitset& operator=(const Bitset&) = delete;
  bool ok() const { return ok_; }
  bool operator()(NodeId id) const {
    const size_t w = id >> 6;
    return w < b_->arraysize && ((b_->array[w] >> (id & 63)) & 1);
  }

 private:
  roaring::api::bitset_t* b_;
  bool ok_ = true;
};

std::vector<Neighbor> pre(const HnswIndex& idx, const float* q, size_t k,
                          const roaring::Roaring& passing, SearchStats* st) {
  const DistFn dist = idx.dist_fn();
  std::priority_queue<Neighbor> heap;  // worst kept result on top
  uint64_t dcs = 0;
  for (uint32_t id : passing) {
    if (id >= idx.size()) continue;
    const Neighbor nb{id, dist(q, idx.vector(id), idx.dim())};
    ++dcs;
    if (heap.size() < k) {
      heap.push(nb);
    } else if (k > 0 && nb < heap.top()) {
      heap.pop();
      heap.push(nb);
    }
  }
  if (st) st->dist_comps += dcs;
  std::vector<Neighbor> out(heap.size());
  for (size_t i = out.size(); i-- > 0;) {
    out[i] = heap.top();
    heap.pop();
  }
  return out;
}

}  // namespace

std::vector<Neighbor> search_filtered(Strategy s, const HnswIndex& idx, const float* q, size_t k,
                                      size_t ef, const roaring::Roaring& passing, SearchStats* st,
                                      double alpha, uint64_t budget, PlanDecision* plan) {
  const size_t card = static_cast<size_t>(passing.cardinality());
  const size_t want = std::min(k, card);
  if (want == 0) return {};
  if (s == Strategy::Auto) {
    PlannerConfig cfg;
    cfg.alpha = alpha;
    const Planner planner(idx.mean_degree0(), cfg);  // cached: no per-query sampling
    double local_s = -1.0;
    // No probe when |S| is tiny (Pre anyway) or s >= post_min_s (Post anyway: if the filter is
    // anti-correlated, Post falls back to Pre by itself; SIFT100k anti s=50%: Post 446 QPS vs
    // Pre 456). The probe cost ~20 us/query there for nothing (Auto at 0.63-0.84 of Post).
    const double s_global = static_cast<double>(card) / static_cast<double>(idx.size());
    if (!planner.PreWithoutProbe(card, k, ef) && s_global < cfg.post_min_s) {
      // Zero-DC probe of q's level-0 neighbourhood (its descent DCs count as search work).
      const LocalProbe lp = probe_local(idx, q, passing, 2);
      if (st) st->dist_comps += lp.descent_dist_comps;
      if (lp.checked > 0) local_s = lp.local_s;
    }
    const PlanDecision d = planner.Plan(card, idx.size(), k, ef, local_s);
    if (plan) *plan = d;
    return search_filtered(d.strategy, idx, q, k, ef, passing, st, alpha,
                           budget ? budget : d.budget);
  }
  if (st) st->strategy = s;
  if (s == Strategy::Pre) return pre(idx, q, k, passing, st);

  std::vector<Neighbor> out;
  if (s == Strategy::Post) {
    const double sel = static_cast<double>(card) / static_cast<double>(idx.size());
    const auto need = static_cast<size_t>(std::ceil(alpha * static_cast<double>(k) / sel));
    const size_t ef2 = std::min<size_t>(2048, std::max(ef, need));
    auto r = idx.search(q, ef2, ef2, [](NodeId) { return true; }, FilterMode::Strict, st);
    for (const auto& nb : r) {  // <= ef2 checks: Roaring contains, no per-query bitset
      if (out.size() == k) break;
      if (passing.contains(nb.id)) out.push_back(nb);
    }
  } else {
    const Bitset bitset(passing);
    if (!bitset.ok()) return pre(idx, q, k, passing, st);  // allocation failure: stay correct
    auto bits = [&bitset](NodeId id) { return bitset(id); };
    if (s == Strategy::TraverseStrict) {
      out = idx.search(q, k, ef, bits, FilterMode::Strict, st);
    } else {
      // A search that hit its budget stopped early: its results may be far from the true top-k
      // even when there are k of them (SIFT100k, s = 1%: recall 0.77). The roadmap rule is
      // "stop at the budget, then the planner falls back to pre-filter", so treat it like too
      // few results.
      SearchStats local;
      out = idx.search(q, k, ef, bits, FilterMode::Permissive, &local,
                       budget ? budget : 2 * static_cast<uint64_t>(card));
      if (st) {
        st->dist_comps += local.dist_comps;
        st->hops += local.hops;
        st->visited += local.visited;
        st->budget_hit = st->budget_hit || local.budget_hit;
      }
      if (local.budget_hit) {
        if (st) st->fallback = true;
        return pre(idx, q, k, passing, st);
      }
    }
  }
  if (out.size() < want) {
    if (st) st->fallback = true;
    return pre(idx, q, k, passing, st);
  }
  return out;
}

}  // namespace vecdb
