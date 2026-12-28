// Checkpoint and compaction: searches go on meanwhile, both can start by themselves, and a batch of
// inserts shares one fsync. Crashes in all of these: test_powerloss.cc and tools/crash_harness.cc.
#include <gtest/gtest.h>
#include <stdlib.h>

#include <atomic>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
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
constexpr uint32_t kDim = 8;

std::vector<float> MakeVec(uint64_t seed) {
  std::vector<float> v(kDim);
  for (uint32_t d = 0; d < kDim; ++d)
    v[d] = static_cast<float>(splitmix64(seed * 1000003 + d) >> 40) / (1 << 24);
  return v;
}

// Stops the snapshot's fsync until Release(), like a very slow disk.
class GateEnv final : public Env {
 public:
  explicit GateEnv(Env* base) : base_(base) {}
  void Close() {
    std::lock_guard<std::mutex> l(mu_);
    open_ = false;
  }
  void Release() {
    std::lock_guard<std::mutex> l(mu_);
    open_ = true;
    cv_.notify_all();
  }
  void WaitUntilStuck() {
    std::unique_lock<std::mutex> l(mu_);
    cv_.wait(l, [&] { return stuck_; });
  }
  Status NewWritableFile(const std::string& p, std::unique_ptr<WritableFile>* o) override {
    std::unique_ptr<WritableFile> f;
    Status s = base_->NewWritableFile(p, &f);
    if (s.ok()) *o = std::make_unique<File>(this, p.ends_with("snap.tmp"), std::move(f));
    return s;
  }
  Status NewAppendableFile(const std::string& p, std::unique_ptr<WritableFile>* o) override {
    return base_->NewAppendableFile(p, o);
  }
  Status NewSequentialFile(const std::string& p, std::unique_ptr<SequentialFile>* o) override {
    return base_->NewSequentialFile(p, o);
  }
  uint64_t FileSize(const std::string& p) override { return base_->FileSize(p); }
  Status Rename(const std::string& a, const std::string& b) override { return base_->Rename(a, b); }
  Status SyncDir(const std::string& d) override { return base_->SyncDir(d); }
  Status Truncate(const std::string& p, uint64_t n) override { return base_->Truncate(p, n); }
  Status List(const std::string& d, std::vector<std::string>* o) override {
    return base_->List(d, o);
  }
  Status Remove(const std::string& p) override { return base_->Remove(p); }

 private:
  class File final : public WritableFile {
   public:
    File(GateEnv* env, bool snapshot, std::unique_ptr<WritableFile> f)
        : env_(env), snapshot_(snapshot), f_(std::move(f)) {}
    Status Append(std::span<const std::byte> b) override { return f_->Append(b); }
    Status Sync() override {
      if (snapshot_) {
        std::unique_lock<std::mutex> l(env_->mu_);
        env_->stuck_ = !env_->open_;
        env_->cv_.notify_all();
        env_->cv_.wait(l, [&] { return env_->open_; });
        env_->stuck_ = false;
      }
      return f_->Sync();
    }
    Status Close() override { return f_->Close(); }

   private:
    GateEnv* env_;
    bool snapshot_;
    std::unique_ptr<WritableFile> f_;
  };
  Env* base_;
  std::mutex mu_;
  std::condition_variable cv_;
  bool open_ = true, stuck_ = false;
};

class MaintenanceTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (fs::temp_directory_path() / "vecdb_mnt_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    dir_ = tmpl;
  }
  void TearDown() override { fs::remove_all(dir_); }
  Options Opts(Env* env = nullptr) const {
    Options o;
    o.dir = dir_ + "/db";
    o.dim = kDim;
    o.schema.attrs = {"a"};
    o.hnsw.ef_construction = 40;
    o.sync = SyncPolicy::None;
    o.checkpoint_every = 0;
    o.env = env;
    return o;
  }
  static std::unique_ptr<VecDB> OpenOk(const Options& o) {
    auto r = VecDB::Open(o);
    EXPECT_FALSE(is_error(r)) << (is_error(r) ? std::get<Status>(r).ToString() : "");
    if (is_error(r)) return nullptr;
    return std::get<std::unique_ptr<VecDB>>(std::move(r));
  }
  static void Put(VecDB& db, uint64_t lo, uint64_t hi) {
    for (uint64_t i = lo; i < hi; ++i) {
      const AttrValue at[] = {{0, static_cast<uint32_t>(i % 5)}};
      ASSERT_TRUE(db.Insert(i, MakeVec(i), at).ok()) << i;
    }
  }
  static VecId Nearest(VecDB& db, uint64_t id) {
    auto r = db.Search(MakeVec(id), 1, True{});
    EXPECT_FALSE(is_error(r));
    return is_error(r) || std::get<Hits>(r).empty() ? ~0ull : std::get<Hits>(r)[0].first;
  }
  size_t Files(const std::string& prefix) const {
    size_t n = 0;
    for (const auto& e : fs::directory_iterator(dir_ + "/db"))
      n += e.path().filename().string().rfind(prefix, 0) == 0;
    return n;
  }
  std::string dir_;
};

}  // namespace

// No timing: the snapshot's fsync does not return until the searches have.
TEST_F(MaintenanceTest, SearchesRunWhileCheckpointAndCompactWaitForTheDisk) {
  auto posix = NewPosixEnv();
  GateEnv gate(posix.get());
  auto db = OpenOk(Opts(&gate));
  ASSERT_TRUE(db);
  Put(*db, 0, 300);
  for (uint64_t i = 0; i < 300; i += 3) ASSERT_TRUE(db->Remove(i).ok());
  for (const bool compact : {false, true}) {
    gate.Close();
    Status done;
    std::thread t([&] { done = compact ? db->Compact() : db->Checkpoint(); });
    gate.WaitUntilStuck();
    for (uint64_t i = 1; i < 300; i += 3) EXPECT_EQ(Nearest(*db, i), i);
    auto filtered = db->Search(MakeVec(1), 300, Eq{0, 1});
    ASSERT_FALSE(is_error(filtered));
    EXPECT_EQ(std::get<Hits>(filtered).size(), 40u);
    EXPECT_EQ(db->stats().tombstones, 100u);  // still the old index
    gate.Release();
    t.join();
    EXPECT_TRUE(done.ok()) << done.ToString();
    EXPECT_EQ(db->stats().tombstones, compact ? 0u : 100u);
    for (uint64_t i = 1; i < 300; i += 3) EXPECT_EQ(Nearest(*db, i), i);
  }
}

// A compaction whose snapshot fails must leave index, files and later writes as they were.
TEST_F(MaintenanceTest, FailedCompactionChangesNothing) {
  auto posix = NewPosixEnv();
  FaultInjectionEnv env(posix.get());
  auto db = OpenOk(Opts(&env));
  ASSERT_TRUE(db);
  Put(*db, 0, 100);
  for (uint64_t i = 0; i < 50; ++i) ASSERT_TRUE(db->Remove(i).ok());
  env.FailSyncAfter(1);  // 0: the log, 1: snap.tmp
  EXPECT_FALSE(db->Compact().ok());
  EXPECT_EQ(db->stats().tombstones, 50u);
  EXPECT_EQ(Files("snap"), 0u);
  EXPECT_EQ(Nearest(*db, 70), 70u);
  Put(*db, 200, 210);
  ASSERT_TRUE(db->Compact().ok());
  EXPECT_EQ(db->stats().nodes, 60u);
  db.reset();
  db = OpenOk(Opts());
  ASSERT_TRUE(db);
  EXPECT_EQ(db->stats().live, 60u);
}

TEST_F(MaintenanceTest, AutomaticCheckpointBoundsTheLog) {
  Options o = Opts();
  o.checkpoint_every = 100;
  {
    auto db = OpenOk(o);
    ASSERT_TRUE(db);
    Put(*db, 0, 99);
    EXPECT_EQ(Files("snap-"), 0u);
    EXPECT_EQ(db->stats().log_records, 99u);
    ASSERT_TRUE(db->Remove(5).ok());  // deletes count too
    EXPECT_EQ(Files("snap-"), 1u);
    EXPECT_EQ(db->stats().log_records, 0u);
    Put(*db, 100, 1000);
    EXPECT_LT(db->stats().log_records, 250u);  // at most a quarter of the 1,000 nodes
    EXPECT_TRUE(db->stats().maintenance.ok());
  }
  {
    auto db = OpenOk(o);  // the count goes on after a reopen
    ASSERT_TRUE(db);
    EXPECT_EQ(db->stats().live, 998u);
    const uint64_t before = db->stats().log_records;
    ASSERT_TRUE(db->Insert(5000, MakeVec(5000), {}).ok());
    EXPECT_EQ(db->stats().log_records, before + 1);
  }
  o.checkpoint_every = 0;
  auto db = OpenOk(o);
  ASSERT_TRUE(db);
  Put(*db, 6000, 7000);
  EXPECT_GE(db->stats().log_records, 1000u);  // off
}

// The write that triggers a failing checkpoint has succeeded and must say so.
TEST_F(MaintenanceTest, FailedAutomaticCheckpointDoesNotFailTheWrite) {
  auto posix = NewPosixEnv();
  FaultInjectionEnv env(posix.get());
  Options o = Opts(&env);
  o.checkpoint_every = 100;
  auto db = OpenOk(o);
  ASSERT_TRUE(db);
  Put(*db, 0, 99);
  env.FailSyncAfter(1);  // 0: the log, 1: snap.tmp
  Put(*db, 99, 100);
  EXPECT_FALSE(db->stats().maintenance.ok());
  EXPECT_EQ(Files("snap-"), 0u);
  Put(*db, 100, 1099);
  EXPECT_FALSE(db->stats().maintenance.ok());  // not retried at every write
  Put(*db, 1099, 1101);
  EXPECT_TRUE(db->stats().maintenance.ok());
  EXPECT_EQ(Files("snap-"), 1u);
}

TEST_F(MaintenanceTest, AutomaticCompaction) {
  Options o = Opts();
  o.compact_at = 0.4;
  auto db = OpenOk(o);
  ASSERT_TRUE(db);
  Put(*db, 0, 2500);
  for (uint64_t i = 0; i < 999; ++i) ASSERT_TRUE(db->Remove(i).ok());
  EXPECT_EQ(db->stats().tombstones, 999u);
  ASSERT_TRUE(db->Remove(999).ok());  // 1,000 of 2,500
  EXPECT_EQ(db->stats().tombstones, 0u);
  EXPECT_EQ(db->stats().nodes, 1500u);
  EXPECT_EQ(Nearest(*db, 1700), 1700u);
  for (const double bad : {-0.1, 1.0, 7.0, std::nan("")}) {
    o.compact_at = bad;
    o.dir = dir_ + "/other";
    EXPECT_TRUE(is_error(VecDB::Open(o)));
  }
}

TEST_F(MaintenanceTest, BatchSharesOneFsyncAndIsCheckedFirst) {
  auto posix = NewPosixEnv();
  RecordingEnv env(posix.get());
  Options o = Opts(&env);
  o.sync = SyncPolicy::EveryRecord;
  auto db = OpenOk(o);
  ASSERT_TRUE(db);
  std::vector<std::vector<float>> vecs;
  for (uint64_t i = 0; i < 100; ++i) vecs.push_back(MakeVec(i));
  const AttrValue at[] = {{0, 7}}, unknown[] = {{3, 1}};
  std::vector<InsertItem> items;
  for (uint64_t i = 0; i < 100; ++i) items.push_back({i, vecs[i], at});
  env.clear();
  ASSERT_TRUE(db->InsertBatch(items).ok());
  size_t syncs = 0;
  for (const auto& c : env.calls()) syncs += c.rfind("Sync ", 0) == 0;
  EXPECT_EQ(syncs, 1u);
  EXPECT_EQ(db->stats().live, 100u);
  for (uint64_t i = 0; i < 100; ++i) EXPECT_EQ(Nearest(*db, i), i);
  EXPECT_TRUE(db->InsertBatch({}).ok());

  const auto a = MakeVec(200), b = MakeVec(201);
  const std::vector<float> short_vec(3), nan_vec(kDim, std::nanf(""));
  const struct {
    InsertItem bad;
    Status::Code code;
  } cases[] = {{{5, b, {}}, Status::Code::kAlreadyExists},
               {{200, b, {}}, Status::Code::kInvalidArgument},  // twice in the batch
               {{201, short_vec, {}}, Status::Code::kInvalidArgument},
               {{201, nan_vec, {}}, Status::Code::kInvalidArgument},
               {{201, b, unknown}, Status::Code::kInvalidArgument}};
  for (const auto& c : cases) {
    const InsertItem batch[] = {{200, a, {}}, c.bad};
    const Status s = db->InsertBatch(batch);
    EXPECT_EQ(s.code(), c.code) << s.ToString();
    EXPECT_NE(s.message().find("item 1: "), std::string::npos) << s.ToString();
    EXPECT_EQ(db->stats().live, 100u);  // the good item was not inserted either
  }
}

// A crash at any byte of the batch's log leaves a prefix of the batch.
TEST_F(MaintenanceTest, TornBatchLeavesAPrefix) {
  constexpr uint64_t kN = 12;
  std::vector<std::vector<float>> vecs;
  std::vector<InsertItem> items;
  for (uint64_t i = 0; i < kN; ++i) vecs.push_back(MakeVec(i));
  for (uint64_t i = 0; i < kN; ++i) items.push_back({i, vecs[i], {}});
  {
    auto db = OpenOk(Opts());
    ASSERT_TRUE(db);
    ASSERT_TRUE(db->InsertBatch(items).ok());
  }
  const std::string whole = dir_ + "/whole";
  fs::rename(dir_ + "/db", whole);
  const std::string log = "/" + wal_segment_name(1);
  uint64_t last = 0;
  for (uint64_t len = 32; len <= fs::file_size(whole + log); len += 5) {
    fs::remove_all(dir_ + "/db");
    fs::copy(whole, dir_ + "/db");
    fs::resize_file(dir_ + "/db" + log, len);
    auto db = OpenOk(Opts());
    ASSERT_TRUE(db);
    const uint64_t n = db->stats().live;
    EXPECT_GE(n, last);
    for (uint64_t i = 0; i < n; ++i) EXPECT_EQ(Nearest(*db, i), i);
    last = n;
  }
  EXPECT_GE(last, kN - 1);
}
