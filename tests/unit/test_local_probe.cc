#include <gtest/gtest.h>

#include <cmath>
#include <vector>

#include "core/rng.h"
#include "index/hnsw.h"
#include "query/local_probe.h"

using namespace vecdb;

namespace {

constexpr uint32_t kDim = 16;
constexpr size_t kN = 4000, kClusters = 10;

struct Fixture {
  std::vector<float> data;
  std::vector<uint32_t> label;
  std::vector<float> centers;
  std::unique_ptr<HnswIndex> idx;
  uint64_t s = 5;
  double uni() { return static_cast<double>((splitmix64(s++) >> 11) + 1) * 0x1p-53; }
  double gauss() { return std::sqrt(-2.0 * std::log(uni())) * std::cos(6.283185307179586 * uni()); }
  Fixture() {
    centers.resize(kClusters * kDim);
    for (auto& x : centers) x = static_cast<float>(10.0 * gauss());
    data.resize(kN * kDim);
    label.resize(kN);
    for (size_t i = 0; i < kN; ++i) {
      label[i] = static_cast<uint32_t>(splitmix64(s++) % kClusters);
      for (uint32_t d = 0; d < kDim; ++d)
        data[i * kDim + d] = centers[label[i] * kDim + d] + static_cast<float>(gauss());
    }
    HnswParams p;
    p.ef_construction = 100;
    idx = std::make_unique<HnswIndex>(kDim, p, &l2_sq_scalar, kN);
    for (size_t i = 0; i < kN; ++i) idx->insert(data.data() + i * kDim);
  }
  roaring::Roaring cluster(uint32_t c) const {
    roaring::Roaring r;
    for (size_t i = 0; i < kN; ++i)
      if (label[i] == c) r.add(static_cast<uint32_t>(i));
    return r;
  }
};

}  // namespace

TEST(LocalProbe, CorrelatedFilterLocalMuchLargerThanGlobal) {
  Fixture f;
  for (uint32_t c = 0; c < kClusters; ++c) {
    const auto S = f.cluster(c);
    const double global_s = static_cast<double>(S.cardinality()) / kN;
    const float* q = f.centers.data() + c * kDim;  // query sits in cluster c
    const LocalProbe lp = probe_local(*f.idx, q, S, 2);
    EXPECT_GT(lp.local_s, 0.8) << "cluster " << c;
    EXPECT_GT(lp.local_s, 3 * global_s) << "cluster " << c;
    EXPECT_GT(lp.descent_dist_comps, 0u);
  }
}

TEST(LocalProbe, AntiCorrelatedFilterLocalNearZero) {
  Fixture f;
  const auto S = f.cluster(0);
  // Queries at the other clusters' centres: S passes globally (~10%) but not locally.
  for (uint32_t c = 1; c < kClusters; ++c) {
    const LocalProbe lp = probe_local(*f.idx, f.centers.data() + c * kDim, S, 2);
    EXPECT_LT(lp.local_s, 0.05) << "cluster " << c;
  }
}

TEST(LocalProbe, CountsAreConsistentAndBounded) {
  Fixture f;
  const auto S = f.cluster(3);
  const uint32_t m0 = f.idx->params().M0;
  const LocalProbe lp = probe_local(*f.idx, f.centers.data() + 3 * kDim, S, 2);
  EXPECT_EQ(lp.checked, 1 + lp.hop1 + lp.hop2);
  EXPECT_EQ(lp.passing, (S.contains(lp.entry) ? 1u : 0u) + lp.hop1_passing + lp.hop2_passing);
  EXPECT_LE(lp.checked, 1 + m0 + m0 * m0);
  EXPECT_LE(lp.hop1, m0);
  const LocalProbe one = probe_local(*f.idx, f.centers.data() + 3 * kDim, S, 1);
  EXPECT_EQ(one.hop2, 0u);
  EXPECT_EQ(one.checked, 1 + one.hop1);
  const LocalProbe from = probe_local_from(*f.idx, lp.entry, S, 2);
  EXPECT_EQ(from.checked, lp.checked);
  EXPECT_EQ(from.descent_dist_comps, 0u);
}

TEST(LocalProbe, EmptyIndexAndEmptyFilter) {
  HnswIndex empty(kDim, HnswParams{}, &l2_sq_scalar, 10);
  std::vector<float> q(kDim, 0.f);
  EXPECT_EQ(probe_local(empty, q.data(), roaring::Roaring{}).checked, 0u);
  Fixture f;
  const LocalProbe lp = probe_local(*f.idx, f.centers.data(), roaring::Roaring{}, 2);
  EXPECT_EQ(lp.passing, 0u);
  EXPECT_EQ(lp.local_s, 0.0);
}

TEST(ChooseV2, Thresholds) {
  EXPECT_EQ(choose_v2(0.005, 0.9, 32, 10), Strategy::Pre);           // below cutoff: never probed
  EXPECT_EQ(choose_v2(0.3, 0.01, 32, 10), Strategy::Pre);            // anti-correlated: d < 1
  EXPECT_EQ(choose_v2(0.9, 0.9, 32, 10), Strategy::Post);            // easy filter
  EXPECT_EQ(choose_v2(0.1, 0.3, 32, 10), Strategy::TraverseStrict);  // d = 9.6
  EXPECT_EQ(choose_v2(0.05, 0.1, 32, 10), Strategy::TraversePermissive);  // d = 3.2
  EXPECT_EQ(choose_v2(0.1, -1.0, 32, 10), Strategy::TraversePermissive);  // unprobed: uses global
  EXPECT_FALSE(should_probe(0.001));
  EXPECT_TRUE(should_probe(0.05));
}
