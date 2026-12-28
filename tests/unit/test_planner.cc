#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/rng.h"
#include "index/hnsw.h"
#include "query/planner.h"
#include "query/strategies.h"

using namespace vecdb;

TEST(Planner, ExtremeSelectivities) {
  const Planner p(32.0);
  constexpr size_t n = 100000;
  auto d = p.Plan(0, n, 10, 100);
  EXPECT_EQ(d.strategy, Strategy::Pre);
  EXPECT_EQ(p.Plan(5, n, 10, 100).strategy, Strategy::Pre);
  d = p.Plan(500, n, 10, 100);  // s = 0.5%
  EXPECT_EQ(d.strategy, Strategy::Pre);
  EXPECT_DOUBLE_EQ(d.s, 0.005);
  EXPECT_FALSE(d.reason.empty());
  d = p.Plan(n, n, 10, 100);
  EXPECT_EQ(d.strategy, Strategy::Post);
  EXPECT_EQ(p.Plan(60000, n, 10, 100).strategy, Strategy::Post);
  EXPECT_EQ(p.Plan(20000, n, 10, 100).strategy, Strategy::TraverseStrict);  // s*d = 6.4
}

TEST(Planner, PermissiveInTheMiddleWithBudget) {
  const Planner p(8.0);  // sparse graph: s*d < 4 for s = 5%
  const auto d = p.Plan(5000, 100000, 10, 100);
  EXPECT_EQ(d.strategy, Strategy::TraversePermissive);
  EXPECT_EQ(d.budget, 2500u);  // |S|/2: past that, Pre (|S| DCs, sequential) is cheaper anyway
  EXPECT_GT(d.est_cost, 0);
}

// Planner v2 cases, from the Day 13 SIFT100k sweep (n = 100k, d = 19.75, ef = 100, k = 10).
TEST(Planner, V2MatchesTheDay13Winners) {
  const Planner p(19.75);
  constexpr size_t n = 100000;
  // indep s = 10%: Pre (6004 QPS) beat strict (recall 0.59), post (4501) and permissive (1457).
  EXPECT_EQ(p.Plan(10000, n, 10, 100, 0.10).strategy, Strategy::Pre);
  // corr s = 10%: the neighbourhood passes => Strict (7451 QPS vs Pre 1820).
  EXPECT_EQ(p.Plan(10059, n, 10, 100, 0.95).strategy, Strategy::TraverseStrict);
  // corr s = 1%: |S| = 1058 <= ef*d => Pre (15080 vs permissive 6069), no probe needed.
  EXPECT_TRUE(p.PreWithoutProbe(1058, 10, 100));
  // anti s = 10% and 50%: nothing passes near q => Pre (2571 vs 300; 468 vs 401).
  EXPECT_EQ(p.Plan(10067, n, 10, 100, 0.0).strategy, Strategy::Pre);
  EXPECT_EQ(p.Plan(50047, n, 10, 100, 0.01).strategy, Strategy::Pre);
  // indep / corr s = 50%: Post.
  EXPECT_EQ(p.Plan(50000, n, 10, 100, 0.5).strategy, Strategy::Post);
  EXPECT_EQ(p.Plan(50050, n, 10, 100, 1.0).strategy, Strategy::Post);
}

// On overlapping clusters strict traversal lost up to 40 % of the results when matches were only as
// dense near the query as anywhere else (tools/bench_planner.cc).
TEST(Planner, StrictNeedsMatchesDenserNearTheQuery) {
  const Planner p(25.0);
  const auto plan = [&](double s, double local) {
    return p.Plan(static_cast<size_t>(s * 60000), 60000, 10, 100, local).strategy;
  };
  EXPECT_EQ(plan(0.2, 0.9), Strategy::TraverseStrict);
  EXPECT_EQ(plan(0.2, 0.22), Strategy::Post);  // as dense as everywhere; cheaper than a scan
  EXPECT_EQ(plan(0.2, 0.35), Strategy::Post);
  EXPECT_EQ(plan(0.1, 0.17), Strategy::Pre);  // here the scan is the cheaper one
  EXPECT_EQ(plan(0.2, 0.01), Strategy::Pre);  // nothing near the query passes
}

TEST(Planner, NeverReturnsAuto) {
  const Planner p(16.0);
  for (size_t card : {0u, 1u, 10u, 100u, 1000u, 5000u, 50000u, 100000u})
    EXPECT_NE(p.Plan(card, 100000, 10, 100).strategy, Strategy::Auto);
}

namespace {
constexpr uint32_t kDim = 8;
constexpr size_t kN = 3000, kK = 10;
}  // namespace

TEST(Planner, AutoReturnsAtLeastMinKS) {
  std::vector<float> data(kN * kDim);
  uint64_t s = 5;
  for (auto& x : data) x = static_cast<float>(splitmix64(s++) >> 40) * 0x1p-24f;
  HnswParams hp;
  hp.ef_construction = 60;
  HnswIndex idx(kDim, hp, &l2_sq_scalar, kN);
  for (size_t i = 0; i < kN; ++i) idx.insert(data.data() + i * kDim);
  EXPECT_GT(Planner::MeanDegree(idx), 1.0);

  for (double frac : {0.0, 0.001, 0.003, 0.02, 0.1, 0.4, 0.8, 1.0}) {
    roaring::Roaring S;
    uint64_t r = 99;
    for (size_t i = 0; i < kN; ++i)
      if (static_cast<double>(splitmix64(r++) >> 11) * 0x1p-53 < frac)
        S.add(static_cast<uint32_t>(i));
    for (size_t qi = 0; qi < 10; ++qi) {
      PlanDecision plan;
      const auto res = search_filtered(Strategy::Auto, idx, data.data() + qi * kDim, kK, 50, S,
                                       nullptr, 2.0, 0, &plan);
      EXPECT_EQ(res.size(), std::min<size_t>(kK, S.cardinality())) << "frac " << frac;
      EXPECT_NE(plan.strategy, Strategy::Auto);
      for (const auto& nb : res) EXPECT_TRUE(S.contains(nb.id));
    }
  }
}
