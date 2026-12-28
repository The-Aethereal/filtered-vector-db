// VecDB v0 (Day 7): basics, Gate 1 (scaled), torn tail, poison, restart twice.
#include <gtest/gtest.h>
#include <stdlib.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "core/rng.h"
#include "storage/fault_env.h"
#include "storage/posix_env.h"
#include "vecdb/db.h"

using namespace vecdb;
namespace fs = std::filesystem;

namespace {

using Hits = std::vector<std::pair<VecId, float>>;

std::vector<float> RandVec(uint64_t seed, uint32_t dim) {
  std::vector<float> v(dim);
  for (uint32_t d = 0; d < dim; ++d) {
    const uint64_t x = splitmix64(seed * 1000003 + d);
    v[d] = static_cast<float>(x >> 40) / static_cast<float>(1 << 24);
  }
  return v;
}

class DbTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (fs::temp_directory_path() / "vecdb_db_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    dir_ = tmpl;
  }
  void TearDown() override { fs::remove_all(dir_); }

  Options Opts(SyncPolicy sync = SyncPolicy::None, uint32_t dim = 8, Env* env = nullptr) const {
    Options o;
    o.dir = dir_ + "/db";
    o.dim = dim;
    o.schema.attrs = {"a", "b"};
    o.hnsw.ef_construction = 50;
    o.sync = sync;
    o.checkpoint_every = 0;  // these tests replay the log
    o.env = env;
    return o;
  }
  static std::unique_ptr<VecDB> OpenOk(const Options& o) {
    auto r = VecDB::Open(o);
    EXPECT_FALSE(is_error(r)) << (is_error(r) ? std::get<Status>(r).ToString() : "");
    if (is_error(r)) return nullptr;
    return std::get<std::unique_ptr<VecDB>>(std::move(r));
  }
  static Hits Search(VecDB& db, const std::vector<float>& q, size_t k,
                     const FilterExpr& f = True{}) {
    auto r = db.Search(q, k, f);
    EXPECT_FALSE(is_error(r));
    return is_error(r) ? Hits{} : std::get<Hits>(std::move(r));
  }
  std::vector<std::string> Segments() const {
    std::vector<std::string> v;
    for (const auto& e : fs::directory_iterator(dir_ + "/db")) {
      const std::string n = e.path().filename().string();
      if (n.rfind("wal-", 0) == 0) v.push_back(n);
    }
    std::sort(v.begin(), v.end());
    return v;
  }

  std::string dir_;
};

TEST_F(DbTest, Basics) {
  auto db = OpenOk(Opts());
  ASSERT_TRUE(db);
  constexpr uint32_t kN = 100;
  for (uint32_t i = 0; i < kN; ++i) {
    AttrValue at[] = {{0, i % 2}, {1, i % 5}};
    ASSERT_TRUE(db->Insert(i, RandVec(i, 8), at).ok());
  }
  EXPECT_EQ(db->Insert(7, RandVec(7, 8), {}).code(), Status::Code::kAlreadyExists);
  EXPECT_EQ(db->Remove(5000).code(), Status::Code::kNotFound);
  EXPECT_EQ(db->Insert(500, std::vector<float>(3), {}).code(), Status::Code::kInvalidArgument);
  AttrValue bad[] = {{1, 0}, {0, 0}};
  EXPECT_EQ(db->Insert(501, RandVec(1, 8), bad).code(), Status::Code::kInvalidArgument);
  AttrValue big[] = {{5, 0}};
  EXPECT_EQ(db->Insert(502, RandVec(1, 8), big).code(), Status::Code::kInvalidArgument);
  EXPECT_FALSE(is_error(db->Search(RandVec(3, 8), 3, True{})));
  EXPECT_TRUE(is_error(db->Search(std::vector<float>(2), 3, True{})));

  auto hits = Search(*db, RandVec(7, 8), 5);
  ASSERT_EQ(hits.size(), 5u);
  EXPECT_EQ(hits[0].first, 7u);
  EXPECT_EQ(hits[0].second, 0.0f);
  for (size_t i = 1; i < hits.size(); ++i) EXPECT_LE(hits[i - 1].second, hits[i].second);

  // Filter: only odd "a".
  for (auto& h : Search(*db, RandVec(7, 8), 10, Eq{0, 1})) EXPECT_EQ(h.first % 2, 1u);

  ASSERT_TRUE(db->Remove(7).ok());
  EXPECT_EQ(db->Remove(7).code(), Status::Code::kNotFound);
  for (auto& h : Search(*db, RandVec(7, 8), 20)) EXPECT_NE(h.first, 7u);
  for (auto& h : Search(*db, RandVec(7, 8), 20, Eq{0, 1})) EXPECT_NE(h.first, 7u);

  AttrValue at[] = {{0, 1}};
  ASSERT_TRUE(db->Insert(7, RandVec(7, 8), at).ok());
  hits = Search(*db, RandVec(7, 8), 1);
  ASSERT_EQ(hits.size(), 1u);
  EXPECT_EQ(hits[0].first, 7u);
  EXPECT_TRUE(db->Checkpoint().ok());
  EXPECT_TRUE(db->Compact().ok());  // implemented by Day 14 (was NotImplemented in v0)
}

TEST_F(DbTest, Gate1ReopenGivesIdenticalResults) {
  // Replay either rebuilds the same graph or it does not: size adds time, not strength. The
  // 100,000-vector version is tools/gate1.cc.
  constexpr uint32_t kN = 4000, kDim = 16, kQ = 200;
  const FilterExpr filter = Eq{0, 3};
  std::vector<Hits> before, before_f;
  {
    auto db = OpenOk(Opts(SyncPolicy::None, kDim));
    ASSERT_TRUE(db);
    for (uint32_t i = 0; i < kN; ++i) {
      AttrValue at[] = {{0, i % 10}, {1, i % 7}};
      ASSERT_TRUE(db->Insert(i, RandVec(i, kDim), at).ok());
    }
    for (uint32_t i = 0; i < kN; i += 50) ASSERT_TRUE(db->Remove(i).ok());
    for (uint32_t q = 0; q < kQ; ++q) {
      before.push_back(Search(*db, RandVec(kN + q, kDim), 10));
      before_f.push_back(Search(*db, RandVec(kN + q, kDim), 10, filter));
    }
  }  // destroyed without a checkpoint
  auto db = OpenOk(Opts(SyncPolicy::None, kDim));
  ASSERT_TRUE(db);
  for (uint32_t q = 0; q < kQ; ++q) {
    ASSERT_EQ(Search(*db, RandVec(kN + q, kDim), 10), before[q]) << "query " << q;
    ASSERT_EQ(Search(*db, RandVec(kN + q, kDim), 10, filter), before_f[q]) << "filtered " << q;
  }
  EXPECT_EQ(db->Remove(0).code(), Status::Code::kNotFound);  // removal survived replay
}

TEST_F(DbTest, TornTailOnReopen) {
  constexpr uint32_t kN = 50;
  {
    auto db = OpenOk(Opts());
    ASSERT_TRUE(db);
    for (uint32_t i = 0; i < kN; ++i) ASSERT_TRUE(db->Insert(i, RandVec(i, 8), {}).ok());
  }
  auto segs = Segments();
  ASSERT_EQ(segs.size(), 1u);
  const fs::path p = fs::path(dir_) / "db" / segs.back();
  fs::resize_file(p, fs::file_size(p) - 5);

  auto db = OpenOk(Opts());
  ASSERT_TRUE(db);
  auto hits = Search(*db, RandVec(0, 8), kN);
  ASSERT_EQ(hits.size(), kN - 1);
  for (auto& h : hits) EXPECT_LT(h.first, kN - 1);
  EXPECT_EQ(db->Remove(kN - 1).code(), Status::Code::kNotFound);
  EXPECT_TRUE(db->Insert(kN - 1, RandVec(kN - 1, 8), {}).ok());  // lsn continues cleanly
}

TEST_F(DbTest, PoisonOnSyncFailureThenRecover) {
  auto posix = NewPosixEnv();
  FaultInjectionEnv fenv(posix.get());
  {
    auto db = OpenOk(Opts(SyncPolicy::EveryRecord, 8, &fenv));
    ASSERT_TRUE(db);
    fenv.FailSyncAfter(3);  // the 4th insert's Sync fails
    for (uint32_t i = 0; i < 3; ++i) ASSERT_TRUE(db->Insert(i, RandVec(i, 8), {}).ok());
    const Status s = db->Insert(3, RandVec(3, 8), {});
    EXPECT_FALSE(s.ok());
    EXPECT_FALSE(db->Insert(10, RandVec(10, 8), {}).ok());  // faults are one-shot; still poisoned
    EXPECT_FALSE(db->Remove(0).ok());
    EXPECT_TRUE(is_error(db->Search(RandVec(0, 8), 3, True{})));
  }
  FaultInjectionEnv fresh(posix.get());
  auto db = OpenOk(Opts(SyncPolicy::EveryRecord, 8, &fresh));
  ASSERT_TRUE(db);
  auto hits = Search(*db, RandVec(0, 8), 10);
  EXPECT_GE(hits.size(), 3u);  // acked records are all there (the unacked 4th may be too)
  EXPECT_LE(hits.size(), 4u);
  EXPECT_TRUE(db->Insert(100, RandVec(100, 8), {}).ok());
}

TEST_F(DbTest, PoisonOnAppendFailure) {
  auto posix = NewPosixEnv();
  FaultInjectionEnv fenv(posix.get());
  auto db = OpenOk(Opts(SyncPolicy::EveryRecord, 8, &fenv));
  ASSERT_TRUE(db);
  fenv.FailAppendAfter(0);
  EXPECT_FALSE(db->Insert(1, RandVec(1, 8), {}).ok());
  EXPECT_FALSE(db->Insert(2, RandVec(2, 8), {}).ok());
  EXPECT_TRUE(is_error(db->Search(RandVec(0, 8), 3, True{})));
}

TEST_F(DbTest, RestartTwiceChainsSegments) {
  for (int round = 0; round < 3; ++round) {
    auto db = OpenOk(Opts());
    ASSERT_TRUE(db);
    if (round > 0) {  // everything from earlier rounds is there
      EXPECT_EQ(Search(*db, RandVec(0, 8), 1000).size(), static_cast<size_t>(round) * 30 - round);
    }
    for (uint32_t i = 0; i < 30; ++i)
      ASSERT_TRUE(db->Insert(round * 100 + i, RandVec(round * 100 + i, 8), {}).ok());
    ASSERT_TRUE(db->Remove(round * 100).ok());
  }
  auto db = OpenOk(Opts());
  ASSERT_TRUE(db);
  EXPECT_EQ(Search(*db, RandVec(0, 8), 1000).size(), 3u * 29);

  const auto segs = Segments();
  ASSERT_GE(segs.size(), 3u);
  auto env = NewPosixEnv();
  uint64_t expect_first = 1;
  for (const auto& s : segs) {
    auto r = WalReader::Open(env.get(), dir_ + "/db/" + s, 8);
    ASSERT_FALSE(is_error(r));
    auto& rd = *std::get<std::unique_ptr<WalReader>>(r);
    EXPECT_EQ(rd.first_lsn(), expect_first) << s;
    expect_first = rd.last_lsn() + 1;
  }
  EXPECT_EQ(expect_first, 3u * 31 + 1);
}

}  // namespace
