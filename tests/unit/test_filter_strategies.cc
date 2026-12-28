#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/rng.h"
#include "index/brute_force.h"
#include "index/hnsw.h"
#include "query/strategies.h"

using namespace vecdb;

namespace {

const DistFn kL2 = l2_sq(detect_simd());  // what the engine uses; accuracy: test_distance.cc

constexpr uint32_t kDim = 16;
constexpr size_t kN = 10000, kQ = 40, kK = 10, kEf = 100;
const Strategy kAll[] = {Strategy::Pre, Strategy::Post, Strategy::TraverseStrict,
                         Strategy::TraversePermissive};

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

struct Fixture {
  std::vector<float> data, queries;
  std::unique_ptr<HnswIndex> idx;
  Fixture() {
    auto all = clustered(kN + kQ, kDim, 20, 11);
    data.assign(all.begin(), all.begin() + kN * kDim);
    queries.assign(all.begin() + kN * kDim, all.end());
    HnswParams p;
    p.ef_construction = 100;
    idx = std::make_unique<HnswIndex>(kDim, p, kL2, kN);
    for (size_t i = 0; i < kN; ++i) idx->insert(data.data() + i * kDim);
  }
  const float* q(size_t i) const { return queries.data() + i * kDim; }
};

const Fixture& fx() {
  static const Fixture f;
  return f;
}

// Each node passes with probability p (independent of position).
roaring::Roaring random_set(double p, uint64_t seed) {
  roaring::Roaring r;
  uint64_t s = seed;
  for (size_t i = 0; i < kN; ++i)
    if (static_cast<double>(splitmix64(s++) >> 11) * 0x1p-53 < p) r.add(static_cast<uint32_t>(i));
  return r;
}

std::vector<Neighbor> brute(const roaring::Roaring& S, const float* q) {
  BruteForce bf(fx().data.data(), kN, kDim, kL2);
  return bf.search(q, kK, [&](NodeId id) { return S.contains(id); });
}

double recall(const std::vector<Neighbor>& got, const std::vector<Neighbor>& want) {
  if (want.empty()) return 1.0;
  size_t hit = 0;
  for (const auto& w : want)
    for (const auto& g : got)
      if (g.id == w.id) {
        ++hit;
        break;
      }
  return static_cast<double>(hit) / static_cast<double>(want.size());
}

}  // namespace

TEST(FilterStrategies, FullSelectivityEqualsUnfilteredSearch) {
  roaring::Roaring all;
  all.addRange(0, kN);
  for (size_t qi = 0; qi < kQ; ++qi) {
    auto want =
        fx().idx->search(fx().q(qi), kK, kEf, [](NodeId) { return true; }, FilterMode::Strict);
    ASSERT_EQ(want.size(), kK);
    for (Strategy s : kAll) {
      SearchStats st;
      auto got = search_filtered(s, *fx().idx, fx().q(qi), kK, kEf, all, &st);
      ASSERT_EQ(got.size(), want.size()) << "strategy " << static_cast<int>(s);
      for (size_t i = 0; i < want.size(); ++i) {
        // Pre is exact; the graph search may differ from it, but all graph strategies must match
        // the unfiltered search exactly.
        if (s == Strategy::Pre) continue;
        EXPECT_EQ(got[i].id, want[i].id) << "strategy " << static_cast<int>(s) << " rank " << i;
      }
      EXPECT_FALSE(st.fallback);
    }
  }
}

TEST(FilterStrategies, PreFilterIsExact) {
  for (double p : {0.001, 0.01, 0.1, 0.5}) {
    auto S = random_set(p, 100 + static_cast<uint64_t>(p * 1000));
    ASSERT_GT(S.cardinality(), 0u);
    for (size_t qi = 0; qi < kQ; ++qi) {
      SearchStats st;
      auto got = search_filtered(Strategy::Pre, *fx().idx, fx().q(qi), kK, kEf, S, &st);
      auto want = brute(S, fx().q(qi));
      ASSERT_EQ(got.size(), want.size());
      for (size_t i = 0; i < want.size(); ++i) {
        EXPECT_EQ(got[i].id, want[i].id);
        EXPECT_EQ(got[i].dist, want[i].dist);
      }
      EXPECT_EQ(st.dist_comps, S.cardinality());
    }
  }
}

TEST(FilterStrategies, StatsReportTheStrategyThatRan) {
  const auto S = random_set(0.1, 7);
  for (Strategy s :
       {Strategy::Pre, Strategy::Post, Strategy::TraverseStrict, Strategy::TraversePermissive}) {
    SearchStats st;
    (void)search_filtered(s, *fx().idx, fx().q(0), kK, kEf, S, &st);
    EXPECT_EQ(st.strategy, s) << strategy_name(s);
  }
  // Auto reports exactly what the planner decided.
  for (double p : {0.001, 0.1, 0.9}) {
    SearchStats st;
    PlanDecision plan;
    (void)search_filtered(Strategy::Auto, *fx().idx, fx().q(0), kK, kEf, random_set(p, 11), &st,
                          2.0, 0, &plan);
    EXPECT_NE(st.strategy, Strategy::Auto);
    EXPECT_EQ(st.strategy, plan.strategy);
  }
  SearchStats none;  // nothing passes: nothing runs
  EXPECT_TRUE(
      search_filtered(Strategy::Auto, *fx().idx, fx().q(0), kK, kEf, roaring::Roaring(), &none)
          .empty());
  EXPECT_EQ(none.strategy, Strategy::Auto);
}

TEST(FilterStrategies, SevenMatchesReturnsSeven) {
  roaring::Roaring S;
  for (uint32_t id : {5u, 777u, 1234u, 4000u, 6001u, 9000u, 9999u}) S.add(id);
  for (size_t qi = 0; qi < 10; ++qi) {
    for (Strategy s : kAll) {
      SearchStats st;
      auto got = search_filtered(s, *fx().idx, fx().q(qi), kK, kEf, S, &st);
      ASSERT_EQ(got.size(), 7u) << "strategy " << static_cast<int>(s);
      std::vector<NodeId> ids;
      for (const auto& nb : got) ids.push_back(nb.id);
      std::sort(ids.begin(), ids.end());
      EXPECT_EQ(ids, (std::vector<NodeId>{5, 777, 1234, 4000, 6001, 9000, 9999}));
      for (size_t i = 1; i < got.size(); ++i) EXPECT_FALSE(got[i] < got[i - 1]);  // nearest first
      if (s == Strategy::Pre) {
        EXPECT_FALSE(st.fallback);
      }
    }
  }
}

TEST(FilterStrategies, PermissiveStopsAtBudgetAndFallbackFillsResults) {
  auto S = random_set(0.003, 5);  // ~30 matches
  ASSERT_GE(S.cardinality(), 10u);
  const uint64_t budget = 200;
  size_t hits = 0;
  for (size_t qi = 0; qi < kQ; ++qi) {
    SearchStats st;
    auto direct = fx().idx->search(
        fx().q(qi), kK, 1000, [&](NodeId id) { return S.contains(id); }, FilterMode::Permissive,
        &st, budget);
    EXPECT_LE(st.dist_comps, budget);
    for (const auto& nb : direct) EXPECT_TRUE(S.contains(nb.id));

    SearchStats st2;
    auto got = search_filtered(Strategy::TraversePermissive, *fx().idx, fx().q(qi), kK, 1000, S,
                               &st2, 2.0, budget);
    EXPECT_EQ(got.size(), std::min<size_t>(kK, S.cardinality()));
    if (st.budget_hit) {
      ++hits;
      EXPECT_TRUE(st2.budget_hit);
      // Budget hit => the planner falls back to Pre, so the result is exact.
      EXPECT_TRUE(st2.fallback);
      auto exact = search_filtered(Strategy::Pre, *fx().idx, fx().q(qi), kK, 1000, S, nullptr);
      ASSERT_EQ(got.size(), exact.size());
      for (size_t j = 0; j < got.size(); ++j) EXPECT_EQ(got[j].id, exact[j].id);
    }
  }
  EXPECT_GT(hits, 0u);  // ef = 1000 never fills with ~30 matches, so the budget must fire
}

// Strict traversal falls apart on random filters below roughly s ~ 1/mean-degree (measured here:
// recall ~0.35 at s = 10%, independent of ef), so its recall bar is checked at s = 30%.
// Permissive traversal has to hold at s = 10%.
// What makes strict traversal cheap: a node that fails the filter costs no distance.
TEST(FilterStrategies, StrictMeasuresOnlyPassingNodes) {
  const auto S = random_set(0.3, 9);
  uint64_t strict_total = 0, permissive_total = 0;
  for (size_t qi = 0; qi < kQ; ++qi) {
    SearchStats way_down, strict, permissive;
    (void)fx().idx->search(
        fx().q(qi), kK, kEf, [](NodeId) { return false; }, FilterMode::Strict,
        &way_down);  // nothing passes on level 0: only the levels above count
    size_t passed = 0;
    auto count = [&](NodeId id) { return S.contains(id) && ++passed; };
    (void)fx().idx->search(fx().q(qi), kK, kEf, count, FilterMode::Strict, &strict);
    EXPECT_LE(strict.dist_comps, way_down.dist_comps + passed);
    (void)fx().idx->search(fx().q(qi), kK, kEf, count, FilterMode::Permissive, &permissive);
    strict_total += strict.dist_comps - way_down.dist_comps;
    permissive_total += permissive.dist_comps - way_down.dist_comps;
  }
  EXPECT_GT(strict_total, kQ * kK);  // it did search (a single query can end in a dead end)
  EXPECT_GT(permissive_total, strict_total);
}

// Two filters that each pass 20 % of the nodes: the nearest ones to the query, and the farthest.
// Only the probe around the query can tell them apart.
TEST(FilterStrategies, AutoLooksAroundTheQuery) {
  const size_t card = kN / 5, ef = 16;
  BruteForce bf(fx().data.data(), kN, kDim, kL2);
  for (size_t qi = 0; qi < 5; ++qi) {
    const float* q = fx().q(qi);
    const auto by_distance = bf.search(q, kN, [](NodeId) { return true; });
    ASSERT_EQ(by_distance.size(), kN);
    roaring::Roaring near, far;
    for (size_t i = 0; i < card; ++i) {
      near.add(by_distance[i].id);
      far.add(by_distance[kN - 1 - i].id);
    }
    PlanDecision plan;
    SearchStats st;
    auto got = search_filtered(Strategy::Auto, *fx().idx, q, kK, ef, near, &st, 2.0, 0, &plan);
    EXPECT_EQ(plan.strategy, Strategy::TraverseStrict) << plan.reason;
    EXPECT_GE(recall(got, brute(near, q)), 0.8);

    st = {};
    got = search_filtered(Strategy::Auto, *fx().idx, q, kK, ef, far, &st, 2.0, 0, &plan);
    EXPECT_EQ(plan.strategy, Strategy::Pre) << plan.reason;
    EXPECT_EQ(recall(got, brute(far, q)), 1.0);
    EXPECT_GT(st.dist_comps, card);  // the way to the query's neighbourhood is counted too
  }
}

TEST(FilterStrategies, TraversalNeverReturnsFailingNodesAndRecall) {
  auto pred_of = [](const roaring::Roaring& S) {
    return [&S](NodeId id) { return S.contains(id); };
  };
  auto S10 = random_set(0.1, 9), S30 = random_set(0.3, 9);
  double strict30 = 0, perm10 = 0;
  for (size_t qi = 0; qi < kQ; ++qi) {
    // Direct traversal (no fallback) so the recall measures the traversal itself.
    auto strict10 = fx().idx->search(fx().q(qi), kK, kEf, pred_of(S10), FilterMode::Strict);
    for (const auto& nb : strict10) EXPECT_TRUE(S10.contains(nb.id));
    auto perm = fx().idx->search(fx().q(qi), kK, kEf, pred_of(S10), FilterMode::Permissive);
    for (const auto& nb : perm) EXPECT_TRUE(S10.contains(nb.id));
    perm10 += recall(perm, brute(S10, fx().q(qi)));
    auto strict = fx().idx->search(fx().q(qi), kK, kEf, pred_of(S30), FilterMode::Strict);
    for (const auto& nb : strict) EXPECT_TRUE(S30.contains(nb.id));
    strict30 += recall(strict, brute(S30, fx().q(qi)));
  }
  EXPECT_GE(strict30 / kQ, 0.9);
  EXPECT_GE(perm10 / kQ, 0.9);
}
