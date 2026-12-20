#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

#include "index/brute_force.h"
#include "index/hnsw.h"

using namespace vecdb;

namespace {

// 2-D grid of side x side points at integer coordinates, linked to their 4 grid neighbors at level
// 0.
std::unique_ptr<HnswIndex> grid_index(int side, std::vector<float>* pts) {
  auto idx = std::make_unique<HnswIndex>(2, HnswParams{}, &l2_sq_scalar, side * side);
  for (int y = 0; y < side; ++y)
    for (int x = 0; x < side; ++x) {
      pts->push_back(static_cast<float>(x));
      pts->push_back(static_cast<float>(y));
      idx->add_node(pts->data() + pts->size() - 2);
    }
  for (int y = 0; y < side; ++y)
    for (int x = 0; x < side; ++x) {
      std::vector<NodeId> nb;
      if (x > 0) nb.push_back(static_cast<NodeId>(y * side + x - 1));
      if (x + 1 < side) nb.push_back(static_cast<NodeId>(y * side + x + 1));
      if (y > 0) nb.push_back(static_cast<NodeId>((y - 1) * side + x));
      if (y + 1 < side) nb.push_back(static_cast<NodeId>((y + 1) * side + x));
      idx->set_neighbors(static_cast<NodeId>(y * side + x), 0, nb);
    }
  return idx;
}

}  // namespace

TEST(Hnsw, SearchLayerOnGridReturnsExactNeighbors) {
  std::vector<float> pts;
  const int side = 20;
  auto idx = grid_index(side, &pts);
  BruteForce bf(pts.data(), side * side, 2, &l2_sq_scalar);
  const float queries[][2] = {{3.2f, 7.1f}, {15.5f, 2.25f}, {19.f, 19.f}, {9.7f, 10.4f}};
  for (const auto& q : queries) {
    Neighbor ep{0, l2_sq_scalar(q, idx->vector(0), 2)};  // start in the corner
    SearchStats st;
    auto got = idx->search_layer(q, std::span<const Neighbor>(&ep, 1), 10, 0, &st);
    auto want = bf.search(q, 10);
    ASSERT_EQ(got.size(), 10u);
    for (size_t i = 0; i < 10; ++i) {
      EXPECT_EQ(got[i].id, want[i].id) << "rank " << i;
      EXPECT_EQ(got[i].dist, want[i].dist);
    }
    EXPECT_GT(st.dist_comps, 0u);
    EXPECT_LT(st.dist_comps, static_cast<uint64_t>(side * side));  // didn't scan everything
  }
}

TEST(Hnsw, NeighborListsAreZeroPaddedAndCapped) {
  HnswIndex idx(2, HnswParams{}, &l2_sq_scalar, 4);
  const float v[2] = {0, 0};
  for (int i = 0; i < 4; ++i) idx.add_node(v);
  std::vector<NodeId> many(100, 1);
  idx.set_neighbors(0, 0, many);
  EXPECT_EQ(idx.neighbors(0, 0).size(), idx.max_degree(0));  // capped at M0
  const NodeId two[] = {2, 3};
  idx.set_neighbors(0, 0, two);
  ASSERT_EQ(idx.neighbors(0, 0).size(), 2u);
  EXPECT_EQ(idx.neighbors(0, 0)[1], 3u);
}

TEST(Hnsw, LevelIsStatelessAndDeterministic) {
  HnswParams p;
  HnswIndex a(2, p, &l2_sq_scalar, 1000), b(2, p, &l2_sq_scalar, 1000);
  const float v[2] = {1, 2};
  for (int i = 0; i < 1000; ++i) a.add_node(v);
  for (int i = 0; i < 1000; ++i) b.add_node(v);
  for (NodeId i = 0; i < 1000; ++i) {
    EXPECT_EQ(a.level(i), hnsw_level(p.seed, i, p.M));
    EXPECT_EQ(a.level(i), b.level(i));
  }
  // A different seed gives a different (but equally valid) assignment.
  int diff = 0;
  for (NodeId i = 0; i < 1000; ++i) diff += hnsw_level(43, i, 16) != hnsw_level(42, i, 16);
  EXPECT_GT(diff, 0);
}

TEST(Hnsw, LevelHistogramDecaysByAboutOneOverM) {
  const uint32_t M = 16;
  std::map<int, double> count;
  const NodeId n = 1'000'000;
  for (NodeId i = 0; i < n; ++i) ++count[hnsw_level(42, i, M)];
  // P(level >= l) = M^-l, so count(l+1)/count(l) ~ 1/M for the well-populated levels.
  for (int l = 0; l < 3; ++l) EXPECT_NEAR(count[l + 1] / count[l], 1.0 / M, 0.01) << "level " << l;
  EXPECT_LE(count.rbegin()->first, kMaxLevel);
}

TEST(Hnsw, HashExtremesGiveFiniteLevels) {
  EXPECT_EQ(hnsw_level_from_hash(UINT64_MAX, 16), 0);  // u = 1 -> level 0
  const int l = hnsw_level_from_hash(0, 16);           // smallest u = 2^-53, never 0
  EXPECT_GE(l, 0);
  EXPECT_LE(l, kMaxLevel);
}
