// Day 9 (B): Checkpoint, retention, recovery from the newest valid snapshot with fallback.
#include <gtest/gtest.h>
#include <stdlib.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include "core/rng.h"
#include "storage/fault_env.h"
#include "storage/posix_env.h"
#include "storage/recording_env.h"
#include "vecdb/db.h"

using namespace vecdb;
namespace fs = std::filesystem;

namespace {

using Hits = std::vector<std::pair<VecId, float>>;

// CI scale of "snapshot at 50k, insert 10k more": raise these to run the full-size scenario.
constexpr uint32_t kN1 = 5000;
constexpr uint32_t kN2 = 1000;
constexpr uint32_t kDim = 16;

std::vector<float> RandVec(uint64_t seed, uint32_t dim) {
  std::vector<float> v(dim);
  for (uint32_t d = 0; d < dim; ++d) {
    const uint64_t x = splitmix64(seed * 1000003 + d);
    v[d] = static_cast<float>(x >> 40) / static_cast<float>(1 << 24);
  }
  return v;
}

// Forwards everything to `base`; the (n+1)-th SyncDir from FailSyncDirAfter(n) returns IOError.
class SyncDirFaultEnv final : public Env {
 public:
  explicit SyncDirFaultEnv(Env* base) : base_(base) {}
  void FailSyncDirAfter(int n) { countdown_ = n; }
  Status NewWritableFile(const std::string& p, std::unique_ptr<WritableFile>* o) override {
    return base_->NewWritableFile(p, o);
  }
  Status NewAppendableFile(const std::string& p, std::unique_ptr<WritableFile>* o) override {
    return base_->NewAppendableFile(p, o);
  }
  Status NewSequentialFile(const std::string& p, std::unique_ptr<SequentialFile>* o) override {
    return base_->NewSequentialFile(p, o);
  }
  uint64_t FileSize(const std::string& p) override { return base_->FileSize(p); }
  Status Rename(const std::string& a, const std::string& b) override { return base_->Rename(a, b); }
  Status SyncDir(const std::string& d) override {
    if (countdown_ == 0) {
      countdown_ = -1;
      return Status::IOError("injected SyncDir failure");
    }
    if (countdown_ > 0) --countdown_;
    return base_->SyncDir(d);
  }
  Status Truncate(const std::string& p, uint64_t n) override { return base_->Truncate(p, n); }
  Status List(const std::string& d, std::vector<std::string>* o) override {
    return base_->List(d, o);
  }
  Status Remove(const std::string& p) override { return base_->Remove(p); }

 private:
  Env* base_;
  int countdown_ = -1;
};

class CheckpointTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (fs::temp_directory_path() / "vecdb_cp_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    root_ = tmpl;
  }
  void TearDown() override { fs::remove_all(root_); }

  std::string Dir(const std::string& name = "db") const { return root_ + "/" + name; }
  Options Opts(const std::string& name = "db", SyncPolicy sync = SyncPolicy::None,
               Env* env = nullptr) const {
    Options o;
    o.dir = Dir(name);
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
    return db.Insert(i, RandVec(i, kDim), at);
  }
  static void PutRange(VecDB& db, uint32_t lo, uint32_t hi) {
    for (uint32_t i = lo; i < hi; ++i) ASSERT_TRUE(Put(db, i).ok()) << i;
  }
  static Hits Search(VecDB& db, uint64_t qseed, size_t k, const FilterExpr& f = True{}) {
    auto r = db.Search(RandVec(qseed, kDim), k, f);
    EXPECT_FALSE(is_error(r));
    return is_error(r) ? Hits{} : std::get<Hits>(std::move(r));
  }
  static std::vector<Hits> Queries(VecDB& db, const FilterExpr& f = True{}) {
    std::vector<Hits> out;
    for (uint32_t q = 0; q < 200; ++q) out.push_back(Search(db, 900000 + q, 10, f));
    return out;
  }
  static std::set<VecId> AllIds(VecDB& db, size_t n) {
    std::set<VecId> ids;
    for (auto& h : Search(db, 1, n + 10)) ids.insert(h.first);
    return ids;
  }
  // Sorted file names in the db dir starting with `prefix`.
  std::vector<std::string> Files(const std::string& prefix, const std::string& name = "db") const {
    std::vector<std::string> v;
    for (const auto& e : fs::directory_iterator(Dir(name))) {
      const std::string n = e.path().filename().string();
      if (n.rfind(prefix, 0) == 0) v.push_back(n);
    }
    std::sort(v.begin(), v.end());
    return v;
  }
  static std::string Snap(uint64_t lsn) {
    char b[64];
    std::snprintf(b, sizeof b, "snap-%020llu.bin", static_cast<unsigned long long>(lsn));
    return b;
  }
  static std::string Wal(uint64_t lsn) { return wal_segment_name(lsn); }
  static std::string ReadFile(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
  }
  static void FlipByte(const std::string& p, size_t at) {
    std::string s = ReadFile(p);
    ASSERT_LT(at, s.size());
    s[at] = static_cast<char>(s[at] ^ 0x5a);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(s.data(), static_cast<std::streamsize>(s.size()));
  }

  std::string root_;
};

TEST_F(CheckpointTest, SnapshotPlusWalReplayIsByteIdenticalToNoCrashRun) {
  constexpr uint32_t kTotal = kN1 + kN2;
  std::vector<Hits> before, before_f;
  {  // A: checkpoint at N1, more inserts and removes, then "crash" (destroy without checkpoint).
    auto db = OpenOk(Opts("a"));
    ASSERT_TRUE(db);
    PutRange(*db, 0, kN1);
    for (uint32_t i = 0; i < kN1; i += 97) ASSERT_TRUE(db->Remove(i).ok());
    ASSERT_TRUE(db->Checkpoint().ok());
    PutRange(*db, kN1, kTotal);
    for (uint32_t i = kN1; i < kTotal; i += 89) ASSERT_TRUE(db->Remove(i).ok());
    before = Queries(*db);
    before_f = Queries(*db, Eq{0, 3});
  }
  {  // B: the same operations without any checkpoint or restart.
    auto db = OpenOk(Opts("b"));
    ASSERT_TRUE(db);
    PutRange(*db, 0, kN1);
    for (uint32_t i = 0; i < kN1; i += 97) ASSERT_TRUE(db->Remove(i).ok());
    PutRange(*db, kN1, kTotal);
    for (uint32_t i = kN1; i < kTotal; i += 89) ASSERT_TRUE(db->Remove(i).ok());
    ASSERT_TRUE(db->Checkpoint().ok());
  }
  auto a = OpenOk(Opts("a"));  // snapshot (N1 + removes) + WAL replay
  ASSERT_TRUE(a);
  EXPECT_EQ(Queries(*a), before);
  EXPECT_EQ(Queries(*a, Eq{0, 3}), before_f);
  ASSERT_TRUE(a->Checkpoint().ok());

  const uint64_t last_lsn = kTotal + (kN1 + 96) / 97 + (kN2 + 88) / 89;
  const std::string fa = ReadFile(Dir("a") + "/" + Snap(last_lsn));
  const std::string fb = ReadFile(Dir("b") + "/" + Snap(last_lsn));
  ASSERT_FALSE(fa.empty());
  EXPECT_TRUE(fa == fb) << "recovered snapshot differs from the no-crash snapshot";
}

TEST_F(CheckpointTest, CorruptNewestSnapshotFallsBackToPreviousPlusRetainedWal) {
  std::vector<Hits> before;
  {
    auto db = OpenOk(Opts());
    ASSERT_TRUE(db);
    PutRange(*db, 0, 1000);
    ASSERT_TRUE(db->Checkpoint().ok());
    PutRange(*db, 1000, 1500);
    ASSERT_TRUE(db->Remove(10).ok());
    ASSERT_TRUE(db->Checkpoint().ok());
    PutRange(*db, 1500, 1700);
    before = Queries(*db);
  }
  EXPECT_EQ(Files("snap-"), (std::vector<std::string>{Snap(1000), Snap(1501)}));
  FlipByte(Dir() + "/" + Snap(1501), 20000);  // inside a section

  auto db = OpenOk(Opts());
  ASSERT_TRUE(db);
  EXPECT_EQ(AllIds(*db, 1700).size(), 1699u);  // 1700 inserted, id 10 removed
  EXPECT_EQ(Queries(*db), before);
  EXPECT_EQ(db->Remove(10).code(), Status::Code::kNotFound);
  EXPECT_TRUE(fs::exists(Dir() + "/" + Snap(1501) + ".bad"));
  ASSERT_TRUE(Put(*db, 5000).ok());
  ASSERT_TRUE(db->Checkpoint().ok());
}

TEST_F(CheckpointTest, SingleCheckpointCorruptedRecoversFromWholeWal) {
  {
    auto db = OpenOk(Opts());
    ASSERT_TRUE(db);
    PutRange(*db, 0, 300);
    ASSERT_TRUE(db->Checkpoint().ok());
    PutRange(*db, 300, 400);
  }
  FlipByte(Dir() + "/" + Snap(300), 10000);
  auto db = OpenOk(Opts());
  ASSERT_TRUE(db);
  EXPECT_EQ(AllIds(*db, 400).size(), 400u);
}

TEST_F(CheckpointTest, RetentionKeepsTwoSnapshotsAndNeededSegments) {
  {
    auto db = OpenOk(Opts());
    ASSERT_TRUE(db);
    for (uint32_t round = 0; round < 4; ++round) {
      PutRange(*db, round * 100, round * 100 + 100);
      ASSERT_TRUE(db->Checkpoint().ok());
      if (round == 2) {  // snaps 200,300: segments 1 and 101 are older than snap 200
        EXPECT_EQ(Files("snap-"), (std::vector<std::string>{Snap(200), Snap(300)}));
        EXPECT_EQ(Files("wal-"), (std::vector<std::string>{Wal(201), Wal(301)}));
      }
    }
    EXPECT_EQ(Files("snap-"), (std::vector<std::string>{Snap(300), Snap(400)}));
    EXPECT_EQ(Files("wal-"), (std::vector<std::string>{Wal(301), Wal(401)}));
    PutRange(*db, 400, 450);
  }
  // The fallback must still be complete: corrupt the newest snapshot and recover from snap 300.
  FlipByte(Dir() + "/" + Snap(400), 5000);
  auto db = OpenOk(Opts());
  ASSERT_TRUE(db);
  EXPECT_EQ(AllIds(*db, 450).size(), 450u);
}

TEST_F(CheckpointTest, CheckpointWithNoNewRecordsKeepsWorking) {
  auto db = OpenOk(Opts());
  ASSERT_TRUE(db);
  EXPECT_TRUE(db->Checkpoint().ok());  // empty DB
  EXPECT_TRUE(db->Checkpoint().ok());
  PutRange(*db, 0, 50);
  EXPECT_TRUE(db->Checkpoint().ok());
  EXPECT_TRUE(db->Checkpoint().ok());  // nothing new since the last one
  ASSERT_TRUE(Put(*db, 50).ok());
  ASSERT_TRUE(db->Remove(3).ok());
  EXPECT_EQ(Search(*db, 50, 1)[0].first, 50u);
  db.reset();
  db = OpenOk(Opts());
  ASSERT_TRUE(db);
  EXPECT_EQ(AllIds(*db, 60).size(), 50u);  // 51 inserted, 1 removed
}

TEST_F(CheckpointTest, EmptySnapshotRoundTrips) {
  {
    auto db = OpenOk(Opts());
    ASSERT_TRUE(db);
    ASSERT_TRUE(db->Checkpoint().ok());
  }
  EXPECT_EQ(Files("snap-"), std::vector<std::string>{Snap(0)});
  auto db = OpenOk(Opts());
  ASSERT_TRUE(db);
  EXPECT_TRUE(Files("snap-").size() == 1 && !fs::exists(Dir() + "/" + Snap(0) + ".bad"));
  PutRange(*db, 0, 10);
  EXPECT_EQ(AllIds(*db, 10).size(), 10u);
}

TEST_F(CheckpointTest, RecordingEnvShowsDurableOrderBeforeAnyDeletion) {
  auto posix = NewPosixEnv();
  RecordingEnv rec(posix.get());
  auto db = OpenOk(Opts("db", SyncPolicy::EveryN, &rec));
  ASSERT_TRUE(db);
  const std::string dir = Dir();
  const std::string tmp = dir + "/snap.tmp";
  PutRange(*db, 0, 50);  // 50 records under EveryN: the last 18 are unsynced
  ASSERT_TRUE(db->Checkpoint().ok());
  PutRange(*db, 50, 100);
  ASSERT_TRUE(db->Checkpoint().ok());
  PutRange(*db, 100, 150);
  rec.clear();
  ASSERT_TRUE(db->Checkpoint().ok());  // third: deletes snap 50 and the segments before it
  const auto calls = rec.calls();

  auto find = [&](const std::string& s, size_t from = 0) -> size_t {
    for (size_t i = from; i < calls.size(); ++i)
      if (calls[i] == s || calls[i].rfind(s + " ", 0) == 0) return i;
    return calls.size();
  };
  const size_t wal_sync = find("Sync " + dir + "/" + Wal(101));
  const size_t tmp_new = find("NewWritableFile " + tmp);
  const size_t app = find("Append " + tmp);
  const size_t tmp_sync = find("Sync " + tmp);
  const size_t close = find("Close " + tmp);
  const size_t rename = find("Rename " + tmp + " " + dir + "/" + Snap(150));
  const size_t syncdir = find("SyncDir " + dir, rename);
  const size_t remove = find("Remove");
  ASSERT_LT(wal_sync, calls.size());
  ASSERT_LT(remove, calls.size());
  EXPECT_LT(wal_sync, tmp_new);  // WAL durable before the snapshot is written
  EXPECT_LT(tmp_new, app);
  EXPECT_LT(app, tmp_sync);
  EXPECT_LT(tmp_sync, close);
  EXPECT_LT(close, rename);
  EXPECT_LT(rename, syncdir);
  EXPECT_LT(syncdir, remove);  // nothing is deleted before the snapshot is fully durable
  // New segment header is synced and its directory entry made durable before retention too.
  const size_t new_seg = find("NewWritableFile " + dir + "/" + Wal(151));
  const size_t new_seg_dir = find("SyncDir " + dir, new_seg);
  EXPECT_LT(syncdir, new_seg);
  EXPECT_LT(new_seg_dir, remove);
  EXPECT_EQ(calls[remove], "Remove " + dir + "/" + Snap(50));
}

TEST_F(CheckpointTest, PowerLossDuringCheckpointKeepsEverySyncedRecord) {
  constexpr uint32_t kBefore = 300, kAfter = 100;
  // With EveryRecord the WAL is already synced, so the checkpoint's Syncs are: #0 = snap.tmp,
  // #1 = the new segment's header, #2 does not exist (the checkpoint succeeds).
  for (int k = 0; k < 3; ++k) {
    SCOPED_TRACE("FailSyncAfter " + std::to_string(k));
    const std::string name = "sync" + std::to_string(k);
    auto posix = NewPosixEnv();
    FaultInjectionEnv fenv(posix.get());
    {
      auto db = OpenOk(Opts(name, SyncPolicy::EveryRecord, &fenv));
      ASSERT_TRUE(db);
      PutRange(*db, 0, kBefore);
      ASSERT_TRUE(db->Checkpoint().ok());
      PutRange(*db, kBefore, kBefore + kAfter);  // acked = synced (EveryRecord)
      fenv.FailSyncAfter(k);
      const Status s = db->Checkpoint();
      EXPECT_EQ(s.ok(), k == 2);
      if (k == 0) {  // snapshot failed, WAL untouched: the DB is still usable
        EXPECT_TRUE(Put(*db, 9000).ok());
        EXPECT_TRUE(db->Checkpoint().ok());
      } else if (k == 1) {  // WAL state uncertain: poisoned
        EXPECT_FALSE(Put(*db, 9000).ok());
      }
      ASSERT_TRUE(fenv.SimulatePowerLoss(k).ok());
    }
    auto db = OpenOk(Opts(name, SyncPolicy::EveryRecord, posix.get()));
    ASSERT_TRUE(db);
    const auto ids = AllIds(*db, 1000);
    for (uint32_t i = 0; i < kBefore + kAfter; ++i) EXPECT_TRUE(ids.count(i)) << i;
  }
}

TEST_F(CheckpointTest, WalSyncFailureInCheckpointPoisonsAndWritesNoSnapshot) {
  auto posix = NewPosixEnv();
  FaultInjectionEnv fenv(posix.get());
  {
    auto db = OpenOk(Opts("db", SyncPolicy::EveryN, &fenv));
    ASSERT_TRUE(db);
    PutRange(*db, 0, 10);  // unsynced under EveryN
    fenv.FailSyncAfter(0);
    EXPECT_FALSE(db->Checkpoint().ok());
    EXPECT_FALSE(Put(*db, 10).ok());
    EXPECT_TRUE(Files("snap-").empty());
    ASSERT_TRUE(fenv.SimulatePowerLoss(3).ok());
  }
  auto db = OpenOk(Opts("db", SyncPolicy::EveryN, posix.get()));
  ASSERT_TRUE(db);
  EXPECT_TRUE(Put(*db, 100).ok());
}

TEST_F(CheckpointTest, PowerLossAroundSnapshotDirSyncKeepsEverySyncedRecord) {
  constexpr uint32_t kBefore = 300, kAfter = 100;
  // SyncDir #0 = after the snapshot rename, #1 = after the new segment is created.
  for (int k = 0; k < 3; ++k) {
    SCOPED_TRACE("FailSyncDirAfter " + std::to_string(k));
    const std::string name = "dir" + std::to_string(k);
    auto posix = NewPosixEnv();
    FaultInjectionEnv fenv(posix.get());
    SyncDirFaultEnv denv(&fenv);
    {
      auto db = OpenOk(Opts(name, SyncPolicy::EveryRecord, &denv));
      ASSERT_TRUE(db);
      PutRange(*db, 0, kBefore);
      ASSERT_TRUE(db->Checkpoint().ok());
      PutRange(*db, kBefore, kBefore + kAfter);
      denv.FailSyncDirAfter(k);
      EXPECT_FALSE(db->Checkpoint().ok());
      ASSERT_TRUE(fenv.SimulatePowerLoss(k).ok());  // unsynced renames / creates are undone
    }
    auto db = OpenOk(Opts(name, SyncPolicy::EveryRecord, posix.get()));
    ASSERT_TRUE(db);
    const auto ids = AllIds(*db, 1000);
    for (uint32_t i = 0; i < kBefore + kAfter; ++i) EXPECT_TRUE(ids.count(i)) << i;
    ASSERT_TRUE(Put(*db, 9000).ok());
    ASSERT_TRUE(db->Checkpoint().ok());
  }
}

TEST_F(CheckpointTest, PoisonedDbCheckpointReturnsPoison) {
  auto posix = NewPosixEnv();
  FaultInjectionEnv fenv(posix.get());
  auto db = OpenOk(Opts("db", SyncPolicy::EveryRecord, &fenv));
  ASSERT_TRUE(db);
  PutRange(*db, 0, 5);
  fenv.FailSyncAfter(0);
  const Status poison = Put(*db, 5);
  ASSERT_FALSE(poison.ok());
  const Status s = db->Checkpoint();
  EXPECT_FALSE(s.ok());
  EXPECT_EQ(s.code(), poison.code());
  EXPECT_EQ(s.ToString(), poison.ToString());
  EXPECT_TRUE(Files("snap-").empty());
}

TEST_F(CheckpointTest, OperationsWorkAfterCheckpoint) {
  auto db = OpenOk(Opts());
  ASSERT_TRUE(db);
  PutRange(*db, 0, 200);
  ASSERT_TRUE(db->Checkpoint().ok());
  ASSERT_TRUE(Put(*db, 200).ok());
  ASSERT_TRUE(db->Remove(7).ok());
  EXPECT_EQ(Put(*db, 8).code(), Status::Code::kAlreadyExists);
  auto hits = Search(*db, 200, 3);
  ASSERT_EQ(hits.size(), 3u);
  EXPECT_EQ(hits[0].first, 200u);
  for (auto& h : Search(*db, 7, 50)) EXPECT_NE(h.first, 7u);
  ASSERT_TRUE(db->Checkpoint().ok());
  ASSERT_TRUE(Put(*db, 7).ok());  // a removed id can come back (new NodeId) across a snapshot
  db.reset();
  db = OpenOk(Opts());
  ASSERT_TRUE(db);
  EXPECT_EQ(AllIds(*db, 300).size(), 201u);
  EXPECT_EQ(Search(*db, 7, 1)[0].first, 7u);
}

}  // namespace
