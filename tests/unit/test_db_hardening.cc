// Directory lock, clean-close sync, Open validation, FileSize I/O error during recovery.
#include <gtest/gtest.h>
#include <stdlib.h>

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

constexpr uint32_t kDim = 8;

std::vector<float> RandVec(uint64_t seed) {
  std::vector<float> v(kDim);
  for (uint32_t d = 0; d < kDim; ++d) {
    const uint64_t x = splitmix64(seed * 1000003 + d);
    v[d] = static_cast<float>(x >> 40) / static_cast<float>(1 << 24);
  }
  return v;
}

// Forwards to `base`; FileSize of a path containing "snap-" reports 0 (a failed stat).
class StatFailEnv final : public Env {
 public:
  explicit StatFailEnv(Env* base) : base_(base) {}
  Status NewWritableFile(const std::string& p, std::unique_ptr<WritableFile>* o) override {
    return base_->NewWritableFile(p, o);
  }
  Status NewAppendableFile(const std::string& p, std::unique_ptr<WritableFile>* o) override {
    return base_->NewAppendableFile(p, o);
  }
  Status NewSequentialFile(const std::string& p, std::unique_ptr<SequentialFile>* o) override {
    return base_->NewSequentialFile(p, o);
  }
  uint64_t FileSize(const std::string& p) override {
    return p.find("snap-") != std::string::npos ? 0 : base_->FileSize(p);
  }
  Status Rename(const std::string& a, const std::string& b) override { return base_->Rename(a, b); }
  Status SyncDir(const std::string& d) override { return base_->SyncDir(d); }
  Status Truncate(const std::string& p, uint64_t s) override { return base_->Truncate(p, s); }
  Status List(const std::string& d, std::vector<std::string>* o) override {
    return base_->List(d, o);
  }
  Status Remove(const std::string& p) override { return base_->Remove(p); }
  Status LockFile(const std::string& p, std::unique_ptr<FileLock>* o) override {
    return base_->LockFile(p, o);
  }

 private:
  Env* base_;
};

class HardeningTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (fs::temp_directory_path() / "vecdb_hard_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    dir_ = tmpl;
  }
  void TearDown() override { fs::remove_all(dir_); }

  Options Opts(SyncPolicy sync = SyncPolicy::None, Env* env = nullptr) const {
    Options o;
    o.dir = dir_ + "/db";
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
  static size_t Count(VecDB& db, size_t k) {
    auto r = db.Search(RandVec(0), k, True{});
    EXPECT_FALSE(is_error(r));
    return is_error(r) ? 0 : std::get<std::vector<std::pair<VecId, float>>>(r).size();
  }

  std::string dir_;
};

TEST_F(HardeningTest, SecondOpenOnSameDirFailsWhileFirstIsAlive) {
  auto first = OpenOk(Opts());
  ASSERT_TRUE(first);
  auto second = VecDB::Open(Opts());
  ASSERT_TRUE(is_error(second));
  const Status& s = std::get<Status>(second);
  EXPECT_EQ(s.code(), Status::Code::kIOError);
  EXPECT_NE(s.ToString().find("locked by another process"), std::string::npos) << s.ToString();
  first.reset();  // destructor releases the lock
  EXPECT_TRUE(OpenOk(Opts()));
}

TEST_F(HardeningTest, CloseReleasesLockAndIsIdempotent) {
  auto first = OpenOk(Opts());
  ASSERT_TRUE(first);
  ASSERT_TRUE(first->Insert(1, RandVec(1), {}).ok());
  ASSERT_TRUE(first->Close().ok());
  EXPECT_TRUE(first->Close().ok());
  EXPECT_FALSE(first->Insert(2, RandVec(2), {}).ok());
  EXPECT_TRUE(is_error(first->Search(RandVec(1), 1, True{})));
  auto second = OpenOk(Opts());  // the closed object is still alive, the lock is gone
  ASSERT_TRUE(second);
  EXPECT_EQ(Count(*second, 5), 1u);
}

TEST_F(HardeningTest, CleanCloseIsDurableUnderSyncNone) {
  constexpr uint32_t kN = 20;
  for (SyncPolicy pol : {SyncPolicy::None, SyncPolicy::EveryN}) {
    fs::remove_all(dir_ + "/db");
    auto posix = NewPosixEnv();
    FaultInjectionEnv fenv(posix.get());
    {
      auto db = OpenOk(Opts(pol, &fenv));
      ASSERT_TRUE(db);
      for (uint32_t i = 0; i < kN; ++i) ASSERT_TRUE(db->Insert(i, RandVec(i), {}).ok());
      ASSERT_TRUE(db->Close().ok());
      ASSERT_TRUE(fenv.DropUnsyncedData().ok());  // power loss after a clean close
    }
    auto db = OpenOk(Opts(pol, posix.get()));
    ASSERT_TRUE(db);
    EXPECT_EQ(Count(*db, 100), size_t{kN});
  }
}

TEST_F(HardeningTest, DestructorSyncsToo) {
  constexpr uint32_t kN = 20;
  auto posix = NewPosixEnv();
  FaultInjectionEnv fenv(posix.get());
  {
    auto db = OpenOk(Opts(SyncPolicy::None, &fenv));
    ASSERT_TRUE(db);
    for (uint32_t i = 0; i < kN; ++i) ASSERT_TRUE(db->Insert(i, RandVec(i), {}).ok());
  }
  ASSERT_TRUE(fenv.DropUnsyncedData().ok());
  auto db = OpenOk(Opts(SyncPolicy::None, posix.get()));
  ASSERT_TRUE(db);
  EXPECT_EQ(Count(*db, 100), size_t{kN});
}

TEST_F(HardeningTest, OpenValidatesDimAndSchemaSize) {
  auto code = [&](Options o) {
    auto r = VecDB::Open(o);
    return is_error(r) ? std::get<Status>(r).code() : Status::Code::kOk;
  };
  Options o = Opts();
  o.dim = 0;
  EXPECT_EQ(code(o), Status::Code::kInvalidArgument);
  o.dim = 65537;
  EXPECT_EQ(code(o), Status::Code::kInvalidArgument);
  o = Opts();
  o.schema.attrs.assign(17, "x");
  for (size_t i = 0; i < 17; ++i) o.schema.attrs[i] = "attr" + std::to_string(i);
  EXPECT_EQ(code(o), Status::Code::kInvalidArgument);
  o.schema.attrs.resize(16);
  EXPECT_EQ(code(o), Status::Code::kOk);
}

TEST_F(HardeningTest, StatFailureDoesNotQuarantineSnapshot) {
  {
    auto db = OpenOk(Opts(SyncPolicy::EveryRecord));
    ASSERT_TRUE(db);
    for (uint32_t i = 0; i < 30; ++i) ASSERT_TRUE(db->Insert(i, RandVec(i), {}).ok());
    ASSERT_TRUE(db->Checkpoint().ok());
  }
  size_t snaps = 0;
  for (const auto& e : fs::directory_iterator(dir_ + "/db"))
    if (e.path().filename().string().rfind("snap-", 0) == 0) ++snaps;
  ASSERT_EQ(snaps, 1u);
  {
    auto posix = NewPosixEnv();
    StatFailEnv senv(posix.get());
    auto db = OpenOk(Opts(SyncPolicy::EveryRecord, &senv));  // falls back to full WAL replay
    ASSERT_TRUE(db);
    EXPECT_EQ(Count(*db, 100), 30u);
  }
  for (const auto& e : fs::directory_iterator(dir_ + "/db")) {
    const std::string n = e.path().filename().string();
    EXPECT_EQ(n.find(".bad"), std::string::npos) << n;
  }
  auto db = OpenOk(Opts(SyncPolicy::EveryRecord));  // the snapshot is still loadable
  ASSERT_TRUE(db);
  EXPECT_EQ(Count(*db, 100), 30u);
}

}  // namespace
