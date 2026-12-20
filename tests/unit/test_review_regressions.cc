// Regression tests for bugs found by the storage + db review
// (docs/reviews/2026-12-20-storage-db.md).
#include <gtest/gtest.h>
#include <stdlib.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "storage/posix_env.h"
#include "storage/wal.h"
#include "vecdb/db.h"

using namespace vecdb;
namespace fs = std::filesystem;

namespace {

// Forwards to a PosixEnv and logs "truncate <path>" / "sync <path>" in call order.
class LoggingEnv final : public Env {
 public:
  LoggingEnv() : base_(NewPosixEnv()) {}
  std::vector<std::string> log;

  Status NewWritableFile(const std::string& p, std::unique_ptr<WritableFile>* o) override {
    return Wrap(base_->NewWritableFile(p, o), p, o);
  }
  Status NewAppendableFile(const std::string& p, std::unique_ptr<WritableFile>* o) override {
    return Wrap(base_->NewAppendableFile(p, o), p, o);
  }
  Status NewSequentialFile(const std::string& p, std::unique_ptr<SequentialFile>* o) override {
    return base_->NewSequentialFile(p, o);
  }
  uint64_t FileSize(const std::string& p) override { return base_->FileSize(p); }
  Status Rename(const std::string& a, const std::string& b) override { return base_->Rename(a, b); }
  Status SyncDir(const std::string& d) override { return base_->SyncDir(d); }
  Status Truncate(const std::string& p, uint64_t n) override {
    log.push_back("truncate " + p);
    return base_->Truncate(p, n);
  }
  Status List(const std::string& d, std::vector<std::string>* o) override {
    return base_->List(d, o);
  }
  Status Remove(const std::string& p) override { return base_->Remove(p); }

 private:
  class File final : public WritableFile {
   public:
    File(LoggingEnv* env, std::string path, std::unique_ptr<WritableFile> f)
        : env_(env), path_(std::move(path)), f_(std::move(f)) {}
    Status Append(std::span<const std::byte> d) override { return f_->Append(d); }
    Status Sync() override {
      env_->log.push_back("sync " + path_);
      return f_->Sync();
    }
    Status Close() override { return f_->Close(); }

   private:
    LoggingEnv* env_;
    std::string path_;
    std::unique_ptr<WritableFile> f_;
  };
  Status Wrap(Status s, const std::string& p, std::unique_ptr<WritableFile>* o) {
    if (s.ok()) *o = std::make_unique<File>(this, p, std::move(*o));
    return s;
  }
  std::unique_ptr<Env> base_;
};

class ReviewRegressions : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (fs::temp_directory_path() / "vecdb_rev_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    root_ = tmpl;
  }
  void TearDown() override { fs::remove_all(root_); }
  Options Opts(uint32_t dim) const {
    Options o;
    o.dir = root_ + "/db";
    o.dim = dim;
    o.schema.attrs = {"a"};
    o.hnsw.ef_construction = 50;
    o.sync = SyncPolicy::None;
    return o;
  }
  static std::unique_ptr<VecDB> OpenOk(const Options& o) {
    auto r = VecDB::Open(o);
    EXPECT_FALSE(is_error(r)) << (is_error(r) ? std::get<Status>(r).ToString() : "");
    if (is_error(r)) return nullptr;
    return std::get<std::unique_ptr<VecDB>>(std::move(r));
  }
  std::string root_;
};

// ReplayWal truncated a torn tail without fsyncing the file. The next segment is then acked while
// the truncate may still be volatile; after a power loss the torn bytes return inside what is by
// then an older segment (= corruption). The truncate must be followed by a Sync of that file.
TEST_F(ReviewRegressions, TornTailTruncateIsSynced) {
  fs::create_directories(root_ + "/db");
  LoggingEnv env;
  const std::string path = root_ + "/db/" + wal_segment_name(1);
  {
    auto w = WalWriter::Create(&env, path, 4, 1, SyncPolicy::EveryRecord);
    ASSERT_FALSE(is_error(w));
    WalRecord rec{RecType::Delete, 1, 7, {}, {}};
    ASSERT_TRUE(std::get<std::unique_ptr<WalWriter>>(w)->Append(rec).ok());
  }
  {
    std::ofstream f(path, std::ios::binary | std::ios::app);
    f << "\x05\x06\x07";  // 3 bytes: a torn record header
  }
  env.log.clear();
  WalReplayResult res;
  ASSERT_TRUE(ReplayWal(
                  &env, root_ + "/db", 4, 0, [](const WalRecord&) { return Status::OK(); }, &res)
                  .ok());
  ASSERT_EQ(res.newest_tail, TailState::TornTail);
  ASSERT_EQ(res.last_lsn, 1u);
  size_t t = env.log.size(), s = env.log.size();
  for (size_t i = 0; i < env.log.size(); ++i) {
    if (env.log[i] == "truncate " + path && t == env.log.size()) t = i;
    if (env.log[i] == "sync " + path && t != env.log.size() && i > t) s = i;
  }
  EXPECT_LT(t, env.log.size()) << "no truncate";
  EXPECT_LT(s, env.log.size()) << "truncate not followed by a sync of the file";
}

// Opening with a different dim renamed every (perfectly good) snapshot to *.bad, after which the
// right Options could no longer recover the data.
TEST_F(ReviewRegressions, WrongOptionsDoNotQuarantineSnapshot) {
  {
    auto db = OpenOk(Opts(4));
    ASSERT_NE(db, nullptr);
    for (uint32_t i = 0; i < 20; ++i) {
      const std::vector<float> v = {float(i), 1.f, 2.f, 3.f};
      const AttrValue a[] = {{0, i % 3}};
      ASSERT_TRUE(db->Insert(i, v, a).ok());
    }
    ASSERT_TRUE(db->Checkpoint().ok());
  }
  auto bad = VecDB::Open(Opts(8));
  ASSERT_TRUE(is_error(bad));
  EXPECT_EQ(std::get<Status>(bad).code(), Status::Code::kInvalidArgument);
  for (const auto& e : fs::directory_iterator(root_ + "/db"))
    EXPECT_NE(e.path().extension(), ".bad") << e.path();
  auto db = OpenOk(Opts(4));
  ASSERT_NE(db, nullptr);
  auto r = db->Search(std::vector<float>{0.f, 1.f, 2.f, 3.f}, 30, True{});
  ASSERT_FALSE(is_error(r));
  using Hits = std::vector<std::pair<VecId, float>>;
  EXPECT_EQ(std::get<Hits>(r).size(), 20u);
}

// A 20-digit file name above 2^64-1 made std::stoull throw out of VecDB::Open.
TEST_F(ReviewRegressions, HugeLsnInFileNameIsIgnored) {
  fs::create_directories(root_ + "/db");
  std::ofstream(root_ + "/db/wal-99999999999999999999.log").put('x');
  std::ofstream(root_ + "/db/snap-99999999999999999999.bin").put('x');
  auto db = OpenOk(Opts(4));
  EXPECT_NE(db, nullptr);
}

}  // namespace
