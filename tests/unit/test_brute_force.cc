#include <gtest/gtest.h>

#include <random>
#include <vector>

#include "eval/filters.h"
#include "eval/recall.h"
#include "index/brute_force.h"

using namespace vecdb;

namespace {
std::vector<float> make_data(size_t n, uint32_t dim, uint32_t seed) {
  std::mt19937 rng(seed);
  std::uniform_int_distribution<int> u(0, 20);  // small integers -> many exact ties, like SIFT
  std::vector<float> v(n * dim);
  for (auto& x : v) x = static_cast<float>(u(rng));
  return v;
}
}  // namespace

TEST(BruteForce, MatchesFullSortWithTiesById) {
  const uint32_t dim = 8;
  const size_t n = 2000;
  auto data = make_data(n, dim, 1);
  auto q = make_data(1, dim, 2);
  BruteForce bf(data.data(), n, dim, &l2_sq_scalar);
  SearchStats st;
  auto res = bf.search(q.data(), 10, &st);
  std::vector<Neighbor> all;
  for (size_t i = 0; i < n; ++i)
    all.push_back(
        Neighbor{static_cast<NodeId>(i), l2_sq_scalar(q.data(), data.data() + i * dim, dim)});
  std::sort(all.begin(), all.end());
  ASSERT_EQ(res.size(), 10u);
  for (size_t i = 0; i < 10; ++i) {
    EXPECT_EQ(res[i].id, all[i].id);
    EXPECT_EQ(res[i].dist, all[i].dist);
  }
  EXPECT_EQ(st.dist_comps, n);
}

TEST(BruteForce, FilterReturnsMinKAndCard) {
  const uint32_t dim = 4;
  auto data = make_data(100, dim, 3);
  BruteForce bf(data.data(), 100, dim, &l2_sq_scalar);
  SearchStats st;
  auto res = bf.search(data.data(), 10, [](NodeId id) { return id % 15 == 0; }, &st);  // 7 pass
  ASSERT_EQ(res.size(), 7u);
  for (auto& nb : res) EXPECT_EQ(nb.id % 15, 0u);
  EXPECT_EQ(st.dist_comps, 7u);  // only passing vectors are compared
  EXPECT_TRUE(bf.search(data.data(), 10, [](NodeId) { return false; }).empty());
}

TEST(Recall, TiesCountByDistance) {
  const float gt[3] = {1.f, 2.f, 2.f};
  // Different ids but the same distances as the truth: full recall.
  std::vector<Neighbor> found = {{5, 1.f}, {9, 2.f}, {7, 2.f}};
  EXPECT_DOUBLE_EQ(eval::recall_at_k(found, gt, 3, 100), 1.0);
  found[2].dist = 3.f;
  EXPECT_NEAR(eval::recall_at_k(found, gt, 3, 100), 2.0 / 3.0, 1e-12);
}

TEST(Recall, DividesByMinKAndCard) {
  const float gt[10] = {1.f, 2.f};
  std::vector<Neighbor> found = {{1, 1.f}, {2, 2.f}};
  EXPECT_DOUBLE_EQ(eval::recall_at_k(found, gt, 10, 2), 1.0);  // only 2 pass
  EXPECT_DOUBLE_EQ(eval::recall_at_k({}, gt, 10, 0), 1.0);     // nothing passes
}

TEST(Filters, NoRegimeMaskCoversAllVectorsWithoutAttrs) {
  io::IntVecs no_attrs;  // official / unfiltered runs load no attributes
  auto m = eval::build_mask(eval::Regime::None, 1000, 50, no_attrs, nullptr, 0, 0);
  ASSERT_EQ(m.size(), 50u);
  for (auto x : m) EXPECT_EQ(x, 1);
}
