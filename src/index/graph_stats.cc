#include "index/graph_stats.h"

#include <numeric>
#include <span>

namespace vecdb {

namespace {

NodeId find(std::vector<NodeId>& parent, NodeId x) {
  while (parent[x] != x) {
    parent[x] = parent[parent[x]];  // path halving
    x = parent[x];
  }
  return x;
}

}  // namespace

ComponentStats passing_components(const HnswIndex& idx, const std::vector<uint8_t>& mask) {
  const size_t n = idx.size();
  std::vector<NodeId> parent(n);
  std::iota(parent.begin(), parent.end(), NodeId{0});
  std::vector<uint32_t> size(n, 1);
  for (size_t i = 0; i < n; ++i) {
    if (!mask[i]) continue;
    for (NodeId v : idx.neighbors(static_cast<NodeId>(i), 0)) {
      if (!mask[v]) continue;
      NodeId a = find(parent, static_cast<NodeId>(i)), b = find(parent, v);
      if (a == b) continue;
      if (size[a] < size[b]) std::swap(a, b);
      parent[b] = a;
      size[a] += size[b];
    }
  }
  ComponentStats s;
  for (size_t i = 0; i < n; ++i) {
    if (!mask[i]) continue;
    ++s.passing;
    if (find(parent, static_cast<NodeId>(i)) != static_cast<NodeId>(i)) continue;  // not a root
    ++s.components;
    s.largest = std::max<size_t>(s.largest, size[i]);
    s.singletons += size[i] == 1;
  }
  return s;
}

size_t reachable_passing(const HnswIndex& idx, const std::vector<uint8_t>& mask, NodeId entry) {
  if (idx.size() == 0) return 0;
  std::vector<uint8_t> seen(idx.size(), 0);
  std::vector<NodeId> queue{entry};
  seen[entry] = 1;
  size_t reached = mask[entry] ? 1 : 0;
  for (size_t head = 0; head < queue.size(); ++head) {
    for (NodeId v : idx.neighbors(queue[head], 0)) {
      if (seen[v] || !mask[v]) continue;
      seen[v] = 1;
      ++reached;
      queue.push_back(v);
    }
  }
  return reached;
}

double mean_degree0(const HnswIndex& idx) {
  if (idx.size() == 0) return 0;
  size_t sum = 0;
  for (size_t i = 0; i < idx.size(); ++i) sum += idx.neighbors(static_cast<NodeId>(i), 0).size();
  return static_cast<double>(sum) / static_cast<double>(idx.size());
}

double mean_passing_neighbors(const HnswIndex& idx, const std::vector<uint8_t>& mask) {
  size_t sum = 0, cnt = 0;
  for (size_t i = 0; i < idx.size(); ++i) {
    if (!mask[i]) continue;
    ++cnt;
    for (NodeId v : idx.neighbors(static_cast<NodeId>(i), 0)) sum += mask[v] ? 1 : 0;
  }
  return cnt ? static_cast<double>(sum) / static_cast<double>(cnt) : 0;
}

NodeId level0_entry(const HnswIndex& idx, const float* q) {
  Neighbor ep{idx.entry_point(), idx.dist_fn()(q, idx.vector(idx.entry_point()), idx.dim())};
  for (int l = idx.max_level(); l > 0; --l)
    ep = idx.search_layer(q, std::span<const Neighbor>(&ep, 1), 1, l).front();
  return ep.id;
}

}  // namespace vecdb
