#include <gtest/gtest.h>

#include <memory>
#include <vector>

#include "core/rng.h"
#include "index/graph_stats.h"
#include "index/hnsw.h"

using namespace vecdb;

namespace {

// n nodes at the origin, no links.
std::unique_ptr<HnswIndex> bare(size_t n) {
  auto idx = std::make_unique<HnswIndex>(2, HnswParams{}, &l2_sq_scalar, n);
  const float v[2] = {0, 0};
  for (size_t i = 0; i < n; ++i) idx->add_node(v);
  idx->set_entry_point(0, 0);
  return idx;
}

void link(HnswIndex& idx, NodeId u, std::vector<NodeId> nb) { idx.set_neighbors(u, 0, nb); }

}  // namespace

TEST(GraphStats, ComponentsOnHandMadeGraph) {
  // 0->1->2 (chain), 3<->4, 5 alone, 6->2 (joins the chain), 7->8 but 8 fails the filter.
  auto idx = bare(9);
  link(*idx, 0, {1});
  link(*idx, 1, {2});
  link(*idx, 3, {4});
  link(*idx, 4, {3});
  link(*idx, 6, {2});
  link(*idx, 7, {8});
  std::vector<uint8_t> mask(9, 1);
  mask[8] = 0;
  auto s = passing_components(*idx, mask);
  EXPECT_EQ(s.passing, 8u);
  EXPECT_EQ(s.components, 4u);  // {0,1,2,6} {3,4} {5} {7}
  EXPECT_EQ(s.largest, 4u);
  EXPECT_EQ(s.singletons, 2u);
  // Failing 1 splits the chain: {0} {2,6} {3,4} {5} {7}.
  mask[1] = 0;
  s = passing_components(*idx, mask);
  EXPECT_EQ(s.passing, 7u);
  EXPECT_EQ(s.components, 5u);
  EXPECT_EQ(s.largest, 2u);
  EXPECT_EQ(s.singletons, 3u);
}

TEST(GraphStats, DirectedReachability) {
  // 0->1->2->3 and 4->0: from 0 everything but 4 is reachable; from 3 only itself.
  auto idx = bare(5);
  link(*idx, 0, {1});
  link(*idx, 1, {2});
  link(*idx, 2, {3});
  link(*idx, 4, {0});
  std::vector<uint8_t> mask(5, 1);
  EXPECT_EQ(reachable_passing(*idx, mask, 0), 4u);
  EXPECT_EQ(reachable_passing(*idx, mask, 3), 1u);
  EXPECT_EQ(reachable_passing(*idx, mask, 4), 5u);
  // Failing 2 blocks the way to 3. A failing entry is still expanded but not counted.
  mask[2] = 0;
  EXPECT_EQ(reachable_passing(*idx, mask, 0), 2u);
  mask[0] = 0;
  EXPECT_EQ(reachable_passing(*idx, mask, 0), 1u);  // just node 1
  // Undirected components would join 4 to the rest, directed reach from 0 does not.
  mask[0] = mask[2] = 1;
  EXPECT_EQ(passing_components(*idx, mask).components, 1u);
}

TEST(GraphStats, DegreeMeans) {
  auto idx = bare(4);
  link(*idx, 0, {1, 2, 3});
  link(*idx, 1, {0});
  EXPECT_DOUBLE_EQ(mean_degree0(*idx), 1.0);
  std::vector<uint8_t> mask = {1, 1, 0, 0};
  // Passing nodes 0 and 1: node 0 has 1 passing neighbour (1), node 1 has 1 (0).
  EXPECT_DOUBLE_EQ(mean_passing_neighbors(*idx, mask), 1.0);
}

TEST(GraphStats, SyntheticHnswFullAndSparseFilter) {
  const uint32_t dim = 8;
  const size_t n = 3000;
  HnswParams p;
  p.M = 8;
  p.M0 = 16;
  p.ef_construction = 50;
  HnswIndex idx(dim, p, &l2_sq_scalar, n);
  uint64_t st = 5;
  std::vector<float> v(dim);
  for (size_t i = 0; i < n; ++i) {
    for (auto& x : v) x = static_cast<float>(splitmix64(st++) >> 40) * 0x1p-24f;
    idx.insert(v.data());
  }
  // s = 1: one component, everything reachable from the entry.
  std::vector<uint8_t> all(n, 1);
  auto s = passing_components(idx, all);
  EXPECT_EQ(s.components, 1u);
  EXPECT_EQ(s.largest, n);
  EXPECT_EQ(reachable_passing(idx, all, level0_entry(idx, v.data())), n);
  // s = 0.5%: far below 1/d-bar, so the passing nodes shatter.
  std::vector<uint8_t> sparse(n, 0);
  size_t cnt = 0;
  for (size_t i = 0; i < n; ++i) {
    sparse[i] = splitmix64(i + 1000) % 200 == 0;
    cnt += sparse[i];
  }
  ASSERT_GT(cnt, 5u);
  s = passing_components(idx, sparse);
  EXPECT_EQ(s.passing, cnt);
  EXPECT_GT(s.components, cnt / 2);
  EXPECT_LT(reachable_passing(idx, sparse, 0), cnt);
}
