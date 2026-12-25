// Metrics end to end: L2 / InnerProduct / Cosine through VecDB (recall vs brute force, distance
// convention, WAL replay and snapshot recovery keep the metric).
#include <gtest/gtest.h>
#include <stdlib.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <unordered_set>
#include <vector>

#include "core/rng.h"
#include "distance/distance.h"
#include "storage/posix_env.h"
#include "storage/wal.h"
#include "vecdb/db.h"

using namespace vecdb;
namespace fs = std::filesystem;

namespace {

using Hits = std::vector<std::pair<VecId, float>>;
constexpr uint32_t kDim = 16;
constexpr size_t kN = 1000;
constexpr size_t kK = 10;

// Roughly Gaussian, centred, with a per-vector scale so norms differ (matters for IP / cosine).
std::vector<float> MakeVec(uint64_t seed) {
  std::vector<float> v(kDim);
  const float scale = 0.5f + static_cast<float>(splitmix64(seed * 7919 + 1) >> 40) / (1 << 24);
  for (uint32_t d = 0; d < kDim; ++d) {
    float s = 0;
    for (uint32_t j = 0; j < 4; ++j)
      s += static_cast<float>(splitmix64(seed * 1000003 + d * 4 + j) >> 40) / (1 << 24);
    v[d] = (s - 2.0f) * scale;
  }
  return v;
}

const char* Name(Metric m) {
  return m == Metric::L2 ? "l2" : m == Metric::InnerProduct ? "ip" : "cosine";
}

class MetricsTest : public ::testing::TestWithParam<Metric> {
 protected:
  void SetUp() override {
    std::string tmpl = (fs::temp_directory_path() / "vecdb_metrics_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    dir_ = tmpl;
  }
  void TearDown() override { fs::remove_all(dir_); }

  Options Opts() const {
    Options o;
    o.dir = dir_ + "/db";
    o.dim = kDim;
    o.schema.attrs = {"a"};
    o.hnsw.ef_construction = 100;
    o.sync = SyncPolicy::None;
    o.metric = GetParam();
    return o;
  }
  static std::unique_ptr<VecDB> OpenOk(const Options& o) {
    auto r = VecDB::Open(o);
    EXPECT_FALSE(is_error(r)) << (is_error(r) ? std::get<Status>(r).ToString() : "");
    if (is_error(r)) return nullptr;
    return std::get<std::unique_ptr<VecDB>>(std::move(r));
  }
  static void Fill(VecDB& db, size_t from, size_t to) {
    const AttrValue attr{0, 0};
    for (size_t i = from; i < to; ++i) {
      const auto v = MakeVec(i);
      ASSERT_TRUE(db.Insert(i, v, std::span<const AttrValue>(&attr, 1)).ok());
    }
  }
  static Hits Search(VecDB& db, const std::vector<float>& q) {
    auto r = db.Search(q, kK, True{});
    EXPECT_FALSE(is_error(r));
    return is_error(r) ? Hits{} : std::get<Hits>(std::move(r));
  }
  // Exact top-k ids among vectors [0, n) under the metric's scalar kernel.
  static std::vector<VecId> Exact(Metric m, const std::vector<float>& q, size_t n) {
    const DistFn f = dist_for(m, SimdLevel::Scalar);
    std::vector<std::pair<float, VecId>> all;
    for (size_t i = 0; i < n; ++i) all.push_back({f(q.data(), MakeVec(i).data(), kDim), i});
    std::sort(all.begin(), all.end());
    std::vector<VecId> ids;
    for (size_t i = 0; i < kK; ++i) ids.push_back(all[i].second);
    return ids;
  }
  double Recall(VecDB& db, size_t n) {
    size_t hit = 0, total = 0;
    for (uint64_t qs = 0; qs < 50; ++qs) {
      const auto q = MakeVec(500000 + qs);
      const auto exact = Exact(GetParam(), q, n);
      const std::unordered_set<VecId> truth(exact.begin(), exact.end());
      for (const auto& h : Search(db, q)) hit += truth.count(h.first);
      total += kK;
    }
    return static_cast<double>(hit) / static_cast<double>(total);
  }

  std::string dir_;
};

TEST_P(MetricsTest, RecallVsBruteForce) {
  auto db = OpenOk(Opts());
  ASSERT_NE(db, nullptr);
  Fill(*db, 0, kN);
  EXPECT_GE(Recall(*db, kN), 0.8) << Name(GetParam());
}

TEST_P(MetricsTest, DistancesUseMetricConvention) {
  auto db = OpenOk(Opts());
  ASSERT_NE(db, nullptr);
  Fill(*db, 0, 200);
  const DistFn f = dist_for(GetParam(), SimdLevel::Scalar);
  const auto q = MakeVec(777777);
  const Hits hits = Search(*db, q);
  ASSERT_EQ(hits.size(), kK);
  for (size_t i = 0; i < hits.size(); ++i) {
    const auto v = MakeVec(hits[i].first);
    EXPECT_FLOAT_EQ(hits[i].second, f(q.data(), v.data(), kDim));
    if (i > 0) {
      EXPECT_LE(hits[i - 1].second, hits[i].second);  // nearest first
    }
  }
  if (GetParam() == Metric::Cosine) {
    for (const auto& h : hits) {
      EXPECT_GE(h.second, -1e-5f);
      EXPECT_LE(h.second, 2.0f + 1e-5f);
    }
  }
}

TEST_P(MetricsTest, ReopenKeepsMetric) {
  const auto q = MakeVec(424242);
  Hits before;
  {
    auto db = OpenOk(Opts());
    ASSERT_NE(db, nullptr);
    Fill(*db, 0, 300);
    before = Search(*db, q);
  }
  {  // WAL replay only
    auto db = OpenOk(Opts());
    ASSERT_NE(db, nullptr);
    EXPECT_EQ(Search(*db, q), before);
    ASSERT_TRUE(db->Checkpoint().ok());
    Fill(*db, 300, 500);  // after the snapshot: replayed from the WAL on the next open
  }
  {  // snapshot + WAL tail
    auto db = OpenOk(Opts());
    ASSERT_NE(db, nullptr);
    const DistFn f = dist_for(GetParam(), SimdLevel::Scalar);
    const Hits h = Search(*db, q);
    ASSERT_EQ(h.size(), kK);
    for (const auto& x : h) {
      const auto v = MakeVec(x.first);
      EXPECT_FLOAT_EQ(x.second, f(q.data(), v.data(), kDim));
    }
    EXPECT_GE(Recall(*db, 500), 0.8);
  }
}

// No snapshot yet: only the WAL header knows the metric. Opening with another one must fail without
// touching the directory; the right metric then still works.
TEST_P(MetricsTest, WalOnlyDbRefusesOtherMetric) {
  const auto q = MakeVec(424242);
  Hits before;
  {
    auto db = OpenOk(Opts());
    ASSERT_NE(db, nullptr);
    Fill(*db, 0, 50);
    before = Search(*db, q);
  }
  auto listing = [&] {
    std::vector<std::pair<std::string, uintmax_t>> v;
    for (const auto& e : fs::directory_iterator(dir_ + "/db"))
      v.emplace_back(e.path().filename().string(), e.file_size());
    std::sort(v.begin(), v.end());
    return v;
  };
  const auto files = listing();
  for (Metric other : {Metric::L2, Metric::InnerProduct, Metric::Cosine}) {
    if (other == GetParam()) continue;
    Options o = Opts();
    o.metric = other;
    auto r = VecDB::Open(o);
    ASSERT_TRUE(is_error(r)) << Name(other);
    EXPECT_EQ(std::get<Status>(r).code(), Status::Code::kInvalidArgument);
    EXPECT_EQ(listing(), files);
  }
  auto db = OpenOk(Opts());
  ASSERT_NE(db, nullptr);
  EXPECT_EQ(Search(*db, q), before);
}

// Databases written before the metric was recorded (version 1 WAL header) still open.
TEST_P(MetricsTest, Version1WalStillOpens) {
  fs::create_directories(dir_ + "/db");
  auto env = NewPosixEnv();
  {
    auto w = WalWriter::Create(env.get(), dir_ + "/db/" + wal_segment_name(1), kDim, 1,
                               SyncPolicy::EveryRecord);
    ASSERT_FALSE(is_error(w));
    ASSERT_TRUE(std::get<std::unique_ptr<WalWriter>>(w)
                    ->Append({RecType::Insert, 1, 7, MakeVec(7), {{0, 0}}})
                    .ok());
  }
  auto db = OpenOk(Opts());
  ASSERT_NE(db, nullptr);
  const Hits h = Search(*db, MakeVec(7));
  ASSERT_EQ(h.size(), 1u);
  EXPECT_EQ(h[0].first, 7u);
}

INSTANTIATE_TEST_SUITE_P(AllMetrics, MetricsTest,
                         ::testing::Values(Metric::L2, Metric::InnerProduct, Metric::Cosine),
                         [](const ::testing::TestParamInfo<Metric>& i) { return Name(i.param); });

TEST(CosineKernel, Basics) {
  const float a[3] = {1, 0, 0}, b[3] = {0, 2, 0}, c[3] = {-3, 0, 0}, z[3] = {0, 0, 0};
  EXPECT_NEAR(cosine_dist_scalar(a, a, 3), 0.0f, 1e-6f);
  EXPECT_NEAR(cosine_dist_scalar(a, b, 3), 1.0f, 1e-6f);
  EXPECT_NEAR(cosine_dist_scalar(a, c, 3), 2.0f, 1e-6f);
  EXPECT_EQ(cosine_dist_scalar(a, z, 3), 1.0f);
  EXPECT_EQ(cosine_dist_scalar(z, z, 3), 1.0f);
}

}  // namespace
