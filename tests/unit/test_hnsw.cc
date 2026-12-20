#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

#include "core/rng.h"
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

// ---- Day 4: insert (simple selection) ----
namespace {

// Deterministic clustered data (own RNG, so libstdc++ and libc++ give the same points).
std::vector<float> clustered(size_t n, uint32_t dim, size_t clusters, uint64_t seed) {
  uint64_t s = seed;
  auto uni = [&] { return static_cast<double>((splitmix64(s++) >> 11) + 1) * 0x1p-53; };
  auto gauss = [&] {
    return std::sqrt(-2.0 * std::log(uni())) * std::cos(6.283185307179586 * uni());
  };
  std::vector<float> c(clusters * dim), out(n * dim);
  for (auto& x : c) x = static_cast<float>(10.0 * gauss());
  for (size_t i = 0; i < n; ++i) {
    const size_t k = splitmix64(s++) % clusters;
    for (uint32_t d = 0; d < dim; ++d)
      out[i * dim + d] = c[k * dim + d] + static_cast<float>(gauss());
  }
  return out;
}

std::unique_ptr<HnswIndex> build(const std::vector<float>& v, uint32_t dim, HnswParams p) {
  const size_t n = v.size() / dim;
  auto idx = std::make_unique<HnswIndex>(dim, p, &l2_sq_scalar, n);
  for (size_t i = 0; i < n; ++i) EXPECT_EQ(idx->insert(v.data() + i * dim), static_cast<NodeId>(i));
  return idx;
}

}  // namespace

TEST(HnswInsert, EmptyAndSingleNode) {
  HnswIndex idx(2, HnswParams{}, &l2_sq_scalar, 1);
  const float q[2] = {0, 0};
  EXPECT_TRUE(idx.search(q, 5, 10, [](NodeId) { return true; }, FilterMode::Strict).empty());
  idx.insert(q);
  EXPECT_EQ(idx.entry_point(), 0u);
  EXPECT_EQ(idx.max_level(), idx.level(0));
  auto r = idx.search(q, 5, 10, [](NodeId) { return true; }, FilterMode::Strict);
  ASSERT_EQ(r.size(), 1u);
  EXPECT_EQ(r[0].id, 0u);
}

TEST(HnswInsert, GraphInvariantsHold) {
  const uint32_t dim = 16;
  HnswParams p;
  p.M = 8;
  p.M0 = 16;
  p.ef_construction = 50;
  auto v = clustered(3000, dim, 20, 7);
  auto idx = build(v, dim, p);
  const size_t n = idx->size();
  int top = 0;
  for (size_t i = 0; i < n; ++i) top = std::max(top, idx->level(static_cast<NodeId>(i)));
  EXPECT_EQ(idx->max_level(), top);
  EXPECT_EQ(idx->level(idx->entry_point()), top);
  std::vector<size_t> per_level(static_cast<size_t>(top) + 1, 0);
  for (size_t i = 0; i < n; ++i)
    for (int l = 0; l <= idx->level(static_cast<NodeId>(i)); ++l)
      ++per_level[static_cast<size_t>(l)];
  for (size_t i = 0; i < n; ++i) {
    const auto id = static_cast<NodeId>(i);
    for (int l = 0; l <= idx->level(id); ++l) {
      auto nb = idx->neighbors(id, l);
      ASSERT_LE(nb.size(), idx->max_degree(l));
      if (per_level[static_cast<size_t>(l)] > 1) {
        EXPECT_GE(nb.size(), 1u) << "isolated node " << id << " at level " << l;
      }
      std::vector<NodeId> s(nb.begin(), nb.end());
      std::sort(s.begin(), s.end());
      EXPECT_EQ(std::adjacent_find(s.begin(), s.end()), s.end()) << "duplicate link";
      for (NodeId x : nb) {
        EXPECT_NE(x, id) << "self-loop";
        ASSERT_LT(x, n);
        EXPECT_GE(idx->level(x), l) << "link to a node that has no layer " << l;
      }
      // Freed / unused slots are zero (byte-identical snapshots later).
      for (size_t j = nb.size(); j < idx->max_degree(l); ++j) EXPECT_EQ(nb.data()[j], 0u);
    }
  }
}

TEST(HnswInsert, BuildIsDeterministic) {
  const uint32_t dim = 8;
  HnswParams p;
  p.ef_construction = 40;
  auto v = clustered(1000, dim, 10, 3);
  auto a = build(v, dim, p), b = build(v, dim, p);
  ASSERT_EQ(a->entry_point(), b->entry_point());
  for (size_t i = 0; i < a->size(); ++i) {
    for (int l = 0; l <= a->level(static_cast<NodeId>(i)); ++l) {
      auto x = a->neighbors(static_cast<NodeId>(i), l), y = b->neighbors(static_cast<NodeId>(i), l);
      ASSERT_TRUE(std::equal(x.begin(), x.end(), y.begin(), y.end()));
    }
  }
}

// Two builds of the same data answer the same 200 queries with identical ids and distances
// (guards the search path, incl. prefetching, against any hidden nondeterminism).
TEST(HnswInsert, QueryResultsAreDeterministic) {
  const uint32_t dim = 8;
  HnswParams p;
  p.ef_construction = 40;
  auto v = clustered(1000, dim, 10, 3);
  auto q = clustered(200, dim, 10, 9);
  auto a = build(v, dim, p), b = build(v, dim, p);
  auto all = [](NodeId) { return true; };
  for (size_t i = 0; i < 200; ++i) {
    auto x = a->search(q.data() + i * dim, 10, 50, all, FilterMode::Permissive);
    auto y = b->search(q.data() + i * dim, 10, 50, all, FilterMode::Permissive);
    ASSERT_EQ(x.size(), y.size());
    for (size_t j = 0; j < x.size(); ++j) {
      ASSERT_EQ(x[j].id, y[j].id);
      ASSERT_EQ(x[j].dist, y[j].dist);
    }
  }
}

// Done-when proxy for CI (SIFT itself is only on B's laptop): recall@10 >= 0.95 at ef=100.
// One Gaussian blob: heuristic selection gives ~0.98 here (hnswlib-level).
TEST(HnswInsert, RecallOnGaussianData) {
  const uint32_t dim = 32;
  const size_t n = 10000, nq = 200;
  HnswParams p;
  p.M = 16;
  p.M0 = 32;
  p.ef_construction = 100;
  auto v = clustered(n + nq, dim, 1, 11);
  std::vector<float> base(v.begin(), v.begin() + static_cast<long>(n * dim));
  auto idx = build(base, dim, p);
  BruteForce bf(base.data(), n, dim, &l2_sq_scalar);
  auto all = [](NodeId) { return true; };
  double hit = 0;
  for (size_t q = 0; q < nq; ++q) {
    const float* qv = v.data() + (n + q) * dim;
    auto gt = bf.search(qv, 10, all);
    auto r = idx->search(qv, 10, 100, all, FilterMode::Strict);
    for (const auto& g : gt) {
      for (const auto& x : r) hit += (x.id == g.id);
    }
  }
  const double recall = hit / (nq * 10.0);
  std::printf("recall@10 (n=%zu, M=16, efC=100, ef=100) = %.4f\n", n, recall);
  EXPECT_GE(recall, 0.95);
}

// ---- Day 5: heuristic selection (Alg. 4) ----

// Points on a line, inserted left to right: every candidate beyond the nearest one is closer to
// that neighbour than to the new point, so the heuristic keeps exactly the adjacent points.
// (Simple selection would link each point to its M nearest.) M = 2: while a node has <= M
// candidates all are kept (as in hnswlib), which only affects points 0-2.
TEST(HnswHeuristic, LineKeepsOnlyAdjacentPoints) {
  const int n = 60;
  std::vector<float> pts(n);
  HnswParams p;
  p.M = 2;
  p.M0 = 4;
  HnswIndex idx(1, p, &l2_sq_scalar, n);
  for (int i = 0; i < n; ++i) {
    pts[static_cast<size_t>(i)] = static_cast<float>(i);
    idx.insert(&pts[static_cast<size_t>(i)]);
  }
  for (int i = 3; i < n; ++i) {
    auto nb = idx.neighbors(static_cast<NodeId>(i), 0);
    std::vector<NodeId> got(nb.begin(), nb.end()), want;
    if (i > 0) want.push_back(static_cast<NodeId>(i - 1));
    if (i + 1 < n) want.push_back(static_cast<NodeId>(i + 1));
    std::sort(got.begin(), got.end());
    EXPECT_EQ(got, want) << "node " << i;
  }
}

// Well-separated clusters: simple selection plateaued near 0.87 even at ef=1000 (no edges between
// clusters). The heuristic keeps long edges, so recall is ~1.0.
TEST(HnswHeuristic, RecallOnClusteredData) {
  const uint32_t dim = 32;
  const size_t n = 10000, nq = 200;
  HnswParams p;
  p.ef_construction = 100;
  auto v = clustered(n + nq, dim, 50, 11);
  std::vector<float> base(v.begin(), v.begin() + static_cast<long>(n * dim));
  auto idx = build(base, dim, p);
  BruteForce bf(base.data(), n, dim, &l2_sq_scalar);
  auto all = [](NodeId) { return true; };
  double hit = 0;
  for (size_t q = 0; q < nq; ++q) {
    const float* qv = v.data() + (n + q) * dim;
    auto gt = bf.search(qv, 10, all);
    auto r = idx->search(qv, 10, 100, all, FilterMode::Strict);
    for (const auto& g : gt) {
      for (const auto& x : r) hit += (x.id == g.id);
    }
  }
  const double recall = hit / (nq * 10.0);
  std::printf("clustered recall@10 (n=%zu, 50 clusters, ef=100) = %.4f\n", n, recall);
  EXPECT_GE(recall, 0.98);
}
