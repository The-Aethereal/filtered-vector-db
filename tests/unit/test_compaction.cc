// Day 14 (B): Compact() removes tombstones, preserves ids, and is crash-safe.
#include <gtest/gtest.h>
#include <stdlib.h>

#include <algorithm>
#include <filesystem>
#include <set>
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
constexpr uint32_t kDim = 16;
constexpr uint32_t kN = 2000;

std::vector<float> RandVec(uint64_t seed) {
  std::vector<float> v(kDim);
  for (uint32_t d = 0; d < kDim; ++d)
    v[d] = static_cast<float>(splitmix64(seed * 1000003 + d) >> 40) / static_cast<float>(1 << 24);
  return v;
}

class CompactionTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (fs::temp_directory_path() / "vecdb_cmp_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    root_ = tmpl;
  }
  void TearDown() override { fs::remove_all(root_); }
  Options Opts(const std::string& name, SyncPolicy sync = SyncPolicy::EveryRecord,
               Env* env = nullptr) const {
    Options o;
    o.dir = root_ + "/" + name;
    o.dim = kDim;
    o.schema.attrs = {"a", "b"};
    o.hnsw.ef_construction = 50;
    o.sync = sync;
    o.env = env;
    return o;
  }
  static std::unique_ptr<VecDB> OpenOk(const Options& o) {
    auto r = VecDB::Open(o);
    EXPECT_FALSE(is_error(r)) << (is_error(r) ? std::get<Status>(r).ToString() : "");
    if (is_error(r)) return nullptr;
    return std::get<std::unique_ptr<VecDB>>(std::move(r));
  }
  static Status Put(VecDB& db, uint32_t i) {
    AttrValue at[] = {{0, i % 10}, {1, i % 7}};
    return db.Insert(i, RandVec(i), at);
  }
  static Hits Search(VecDB& db, uint64_t qseed, size_t k, const FilterExpr& f = True{}) {
    auto r = db.Search(RandVec(qseed), k, f);
    EXPECT_FALSE(is_error(r));
    return is_error(r) ? Hits{} : std::get<Hits>(std::move(r));
  }
  static std::set<VecId> AllIds(VecDB& db) {
    std::set<VecId> ids;
    for (auto& h : Search(db, 1, kN + 100)) ids.insert(h.first);
    return ids;
  }
  static float L2(uint32_t id, uint64_t qseed) {
    const auto a = RandVec(id), b = RandVec(qseed);
    float s = 0;
    for (uint32_t d = 0; d < kDim; ++d) s += (a[d] - b[d]) * (a[d] - b[d]);
    return s;
  }
  // recall@10 over `live` against brute force, for 100 queries.
  static double Recall(VecDB& db, const std::set<VecId>& live, const FilterExpr& f = True{},
                       uint32_t mod_a = 10, int want_a = -1) {
    size_t hit = 0, tot = 0;
    for (uint64_t q = 0; q < 100; ++q) {
      std::vector<std::pair<float, uint32_t>> bf;
      for (VecId id : live) {
        if (want_a >= 0 && id % mod_a != static_cast<uint32_t>(want_a)) continue;
        bf.emplace_back(L2(static_cast<uint32_t>(id), 900000 + q), static_cast<uint32_t>(id));
      }
      std::sort(bf.begin(), bf.end());
      if (bf.size() > 10) bf.resize(10);
      std::set<VecId> truth;
      for (auto& p : bf) truth.insert(p.second);
      for (auto& h : Search(db, 900000 + q, 10, f)) {
        EXPECT_TRUE(live.count(h.first)) << "deleted id returned: " << h.first;
        hit += truth.count(h.first);
      }
      tot += truth.size();
    }
    return tot ? static_cast<double>(hit) / static_cast<double>(tot) : 1.0;
  }
  std::string root_;
};

TEST_F(CompactionTest, DeleteFortyPercentThenCompactKeepsLiveSetAndRecall) {
  auto db = OpenOk(Opts("db"));
  ASSERT_TRUE(db);
  for (uint32_t i = 0; i < kN; ++i) ASSERT_TRUE(Put(*db, i).ok());
  std::set<VecId> live;
  for (uint32_t i = 0; i < kN; ++i) {
    if (i % 5 < 2) {
      ASSERT_TRUE(db->Remove(i).ok());
    } else {
      live.insert(i);
    }
  }
  ASSERT_EQ(live.size(), kN * 3 / 5);
  ASSERT_TRUE(db->Compact().ok());
  EXPECT_EQ(AllIds(*db), live);
  EXPECT_GE(Recall(*db, live), 0.9);
  EXPECT_GE(Recall(*db, live, Eq{0, 3}, 10, 3), 0.9);
  // Removed ids are gone for good: NotFound; a re-insert of a removed id works and is findable.
  EXPECT_FALSE(db->Remove(0).ok());
  ASSERT_TRUE(Put(*db, 0).ok());
  EXPECT_EQ(Search(*db, 0, 1).front().first, 0u);
  // Inserts after compaction work, and survive a restart.
  ASSERT_TRUE(Put(*db, kN + 1).ok());
  live.insert(0);
  live.insert(kN + 1);
  db.reset();
  db = OpenOk(Opts("db"));
  ASSERT_TRUE(db);
  EXPECT_EQ(AllIds(*db), live);
}

TEST_F(CompactionTest, CompactIsDeterministicAndRecoverable) {
  {
    auto db = OpenOk(Opts("db"));
    ASSERT_TRUE(db);
    for (uint32_t i = 0; i < 500; ++i) ASSERT_TRUE(Put(*db, i).ok());
    for (uint32_t i = 0; i < 500; i += 3) ASSERT_TRUE(db->Remove(i).ok());
    ASSERT_TRUE(db->Compact().ok());
    ASSERT_TRUE(db->Compact().ok());  // nothing to drop: still fine
    for (uint32_t i = 500; i < 520; ++i) ASSERT_TRUE(Put(*db, i).ok());  // WAL after the snapshot
  }
  auto db = OpenOk(Opts("db"));
  ASSERT_TRUE(db);
  std::set<VecId> want;
  for (uint32_t i = 0; i < 520; ++i)
    if (i >= 500 || i % 3 != 0) want.insert(i);
  EXPECT_EQ(AllIds(*db), want);
}

TEST_F(CompactionTest, PowerLossDuringCompactionRecoversOldOrNewWithAllAckedRecords) {
  constexpr uint32_t kBase = 300, kExtra = 40;
  std::set<VecId> want;
  for (uint32_t i = 0; i < kBase + kExtra; ++i)
    if (i >= kBase || i % 2) want.insert(i);
  // Syncs during Compact (EveryRecord): #0 snap.tmp, #1 new WAL header. Also fail SyncDir/power
  // loss at several seeds, and a power loss after a successful compaction.
  for (int k = 0; k <= 3; ++k) {
    for (uint64_t seed = 0; seed < 5; ++seed) {
      SCOPED_TRACE("k=" + std::to_string(k) + " seed=" + std::to_string(seed));
      const std::string name = "p" + std::to_string(k) + "_" + std::to_string(seed);
      auto posix = NewPosixEnv();
      FaultInjectionEnv fenv(posix.get());
      {
        auto db = OpenOk(Opts(name, SyncPolicy::EveryRecord, &fenv));
        ASSERT_TRUE(db);
        for (uint32_t i = 0; i < kBase; ++i) ASSERT_TRUE(Put(*db, i).ok());
        for (uint32_t i = 0; i < kBase; i += 2) ASSERT_TRUE(db->Remove(i).ok());
        ASSERT_TRUE(db->Checkpoint().ok());
        for (uint32_t i = kBase; i < kBase + kExtra; ++i) ASSERT_TRUE(Put(*db, i).ok());
        fenv.FailSyncAfter(k);  // k == 3: no failure (only 2 syncs happen)
        (void)db->Compact();
        ASSERT_TRUE(fenv.SimulatePowerLoss(seed).ok());
      }
      auto db = OpenOk(Opts(name, SyncPolicy::EveryRecord, posix.get()));
      ASSERT_TRUE(db);
      EXPECT_EQ(AllIds(*db), want);
      ASSERT_TRUE(Put(*db, 5000).ok());
    }
  }
}

}  // namespace
