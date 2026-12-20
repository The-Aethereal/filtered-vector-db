#include "query/local_probe.h"

#include <algorithm>
#include <span>
#include <vector>

namespace vecdb {

LocalProbe probe_local_from(const HnswIndex& idx, NodeId entry, const roaring::Roaring& passing,
                            size_t hops) {
  LocalProbe r;
  if (idx.size() == 0) return r;
  r.entry = entry;
  hops = std::clamp<size_t>(hops, 1, 2);
  std::vector<NodeId> seen{entry};  // small (<= 1 + M0 + M0^2): sorted vector beats a hash set
  r.checked = 1;
  r.passing = passing.contains(entry) ? 1 : 0;
  // At most kMaxChecks bit tests: enough for a selectivity estimate, and it keeps the probe a few
  // microseconds (the full 1 + M0 + M0^2 neighbourhood cost ~50 us/query on SIFT1M).
  constexpr uint32_t kMaxChecks = 256;
  auto visit = [&](NodeId x, uint32_t& cnt, uint32_t& pass_cnt) {
    if (r.checked >= kMaxChecks) return;
    auto it = std::lower_bound(seen.begin(), seen.end(), x);
    if (it != seen.end() && *it == x) return;
    seen.insert(it, x);
    ++cnt;
    ++r.checked;
    if (passing.contains(x)) {
      ++pass_cnt;
      ++r.passing;
    }
  };
  const std::span<const NodeId> n1 = idx.neighbors(entry, 0);
  for (NodeId a : n1) visit(a, r.hop1, r.hop1_passing);
  if (hops >= 2)
    for (NodeId a : n1) {
      if (r.checked >= kMaxChecks) break;
      for (NodeId b : idx.neighbors(a, 0)) visit(b, r.hop2, r.hop2_passing);
    }
  r.local_s = static_cast<double>(r.passing) / static_cast<double>(r.checked);
  return r;
}

LocalProbe probe_local(const HnswIndex& idx, const float* q, const roaring::Roaring& passing,
                       size_t hops) {
  if (idx.size() == 0 || idx.max_level() < 0) return {};
  SearchStats st;
  Neighbor ep{idx.entry_point(), idx.dist_fn()(q, idx.vector(idx.entry_point()), idx.dim())};
  st.dist_comps = 1;
  for (int l = idx.max_level(); l > 0; --l) {
    auto r = idx.search_layer(q, std::span<const Neighbor>(&ep, 1), 1, l, &st);
    ep = r.front();
  }
  LocalProbe r = probe_local_from(idx, ep.id, passing, hops);
  r.descent_dist_comps = st.dist_comps;
  return r;
}

Strategy choose_v2(double global_s, double local_s, double dbar, size_t k) {
  if (global_s < kPreFilterCutoff) return Strategy::Pre;
  const double s = local_s >= 0.0 ? local_s : global_s;
  const double d = dbar * s;
  if (d < 1.0) return Strategy::Pre;
  if (s * dbar * dbar < static_cast<double>(k)) return Strategy::Pre;
  if (s >= 0.5 && global_s >= 0.2) return Strategy::Post;
  if (d >= 8.0) return Strategy::TraverseStrict;
  return Strategy::TraversePermissive;
}

}  // namespace vecdb
