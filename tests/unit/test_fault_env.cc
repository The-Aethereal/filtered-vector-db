#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

#include "storage/fault_env.h"
#include "storage/posix_env.h"
#include "storage/wal.h"

namespace vecdb {
namespace {

std::span<const std::byte> Bytes(const std::string& s) {
  return {reinterpret_cast<const std::byte*>(s.data()), s.size()};
}

class FaultEnvTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (std::filesystem::temp_directory_path() / "vecdb_fault_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    dir_ = tmpl;
    base_ = NewPosixEnv();
    fenv_ = std::make_unique<FaultInjectionEnv>(base_.get());
  }
  void TearDown() override {
    std::error_code ec;
    std::filesystem::remove_all(dir_, ec);
  }
  std::string P(const std::string& name) const { return dir_ + "/" + name; }

  static std::string Data(size_t n, char c) { return std::string(n, c); }

  // Creates a file with `content`, fully synced (file + directory).
  void Durable(const std::string& name, const std::string& content) {
    std::unique_ptr<WritableFile> f;
    ASSERT_TRUE(fenv_->NewWritableFile(P(name), &f).ok());
    ASSERT_TRUE(f->Append(Bytes(content)).ok());
    ASSERT_TRUE(f->Sync().ok());
    ASSERT_TRUE(f->Close().ok());
    ASSERT_TRUE(fenv_->SyncDir(dir_).ok());
  }
  static std::string Read(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  bool Exists(const std::string& name) const { return std::filesystem::exists(P(name)); }

  std::string dir_;
  std::unique_ptr<Env> base_;
  std::unique_ptr<FaultInjectionEnv> fenv_;
};

TEST_F(FaultEnvTest, UnsyncedAppendsVanish) {
  std::unique_ptr<WritableFile> f;
  ASSERT_TRUE(fenv_->NewWritableFile(P("a"), &f).ok());
  ASSERT_TRUE(fenv_->SyncDir(dir_).ok());
  std::string first = Data(100, 'x');
  ASSERT_TRUE(f->Append(Bytes(first)).ok());
  ASSERT_TRUE(f->Sync().ok());
  ASSERT_TRUE(f->Append(Bytes(Data(50, 'y'))).ok());
  EXPECT_EQ(fenv_->synced_size(P("a")), 100u);
  ASSERT_TRUE(fenv_->SimulatePowerLoss(1, false).ok());
  EXPECT_EQ(Read(P("a")), first);
  EXPECT_EQ(fenv_->synced_size(P("a")), 100u);
}

TEST_F(FaultEnvTest, KeepPrefixIsDeterministicPrefixOfUnsynced) {
  std::string all = Data(100, 'x') + Data(50, 'y');
  bool saw_partial = false;
  for (uint64_t seed = 0; seed < 20; ++seed) {
    std::string sizes[2];
    for (int run = 0; run < 2; ++run) {
      std::filesystem::remove(P("a"));
      FaultInjectionEnv env(base_.get());
      std::unique_ptr<WritableFile> f;
      ASSERT_TRUE(env.NewWritableFile(P("a"), &f).ok());
      ASSERT_TRUE(env.SyncDir(dir_).ok());
      ASSERT_TRUE(f->Append(Bytes(all.substr(0, 100))).ok());
      ASSERT_TRUE(f->Sync().ok());
      ASSERT_TRUE(f->Append(Bytes(all.substr(100))).ok());
      ASSERT_TRUE(env.SimulatePowerLoss(seed).ok());
      sizes[run] = Read(P("a"));
      ASSERT_GE(sizes[run].size(), 100u);
      ASSERT_LE(sizes[run].size(), 150u);
      EXPECT_EQ(sizes[run], all.substr(0, sizes[run].size()));
    }
    EXPECT_EQ(sizes[0], sizes[1]);
    if (sizes[0].size() > 100 && sizes[0].size() < 150) saw_partial = true;
  }
  EXPECT_TRUE(saw_partial);
}

TEST_F(FaultEnvTest, NewFileNeedsSyncDir) {
  Durable("kept", "hello");  // its SyncDir must come before "lost" is created
  std::unique_ptr<WritableFile> f;
  ASSERT_TRUE(fenv_->NewWritableFile(P("lost"), &f).ok());
  ASSERT_TRUE(f->Append(Bytes("abc")).ok());
  ASSERT_TRUE(f->Sync().ok());
  ASSERT_TRUE(fenv_->SimulatePowerLoss(7).ok());
  EXPECT_FALSE(Exists("lost"));
  ASSERT_TRUE(Exists("kept"));
  EXPECT_EQ(Read(P("kept")), "hello");
}

TEST_F(FaultEnvTest, SyncDirMakesNewFileDurable) {
  std::unique_ptr<WritableFile> f;
  ASSERT_TRUE(fenv_->NewWritableFile(P("f"), &f).ok());
  ASSERT_TRUE(f->Append(Bytes("abc")).ok());
  ASSERT_TRUE(f->Sync().ok());
  ASSERT_TRUE(fenv_->SyncDir(dir_).ok());
  ASSERT_TRUE(fenv_->SimulatePowerLoss(7).ok());
  EXPECT_EQ(Read(P("f")), "abc");
}

TEST_F(FaultEnvTest, RenameWithoutSyncDirReverts) {
  Durable("from", "new-bytes");
  Durable("to", "old");
  ASSERT_TRUE(fenv_->Rename(P("from"), P("to")).ok());
  EXPECT_FALSE(Exists("from"));
  ASSERT_TRUE(fenv_->SimulatePowerLoss(3).ok());
  ASSERT_TRUE(Exists("from"));
  EXPECT_EQ(Read(P("from")), "new-bytes");
  EXPECT_EQ(Read(P("to")), "old");
}

TEST_F(FaultEnvTest, RenameWithSyncDirStays) {
  Durable("from", "new-bytes");
  Durable("to", "old");
  ASSERT_TRUE(fenv_->Rename(P("from"), P("to")).ok());
  ASSERT_TRUE(fenv_->SyncDir(dir_).ok());
  ASSERT_TRUE(fenv_->SimulatePowerLoss(3).ok());
  EXPECT_FALSE(Exists("from"));
  EXPECT_EQ(Read(P("to")), "new-bytes");
}

TEST_F(FaultEnvTest, RenameToNewNameReverts) {
  Durable("from", "data");
  ASSERT_TRUE(fenv_->Rename(P("from"), P("fresh")).ok());
  ASSERT_TRUE(fenv_->SimulatePowerLoss(3).ok());
  EXPECT_FALSE(Exists("fresh"));
  EXPECT_EQ(Read(P("from")), "data");
}

TEST_F(FaultEnvTest, RemoveWithoutSyncDirComesBack) {
  Durable("r", "durable");
  ASSERT_TRUE(fenv_->Remove(P("r")).ok());
  EXPECT_FALSE(Exists("r"));
  ASSERT_TRUE(fenv_->SimulatePowerLoss(5).ok());
  ASSERT_TRUE(Exists("r"));
  EXPECT_EQ(Read(P("r")), "durable");
}

TEST_F(FaultEnvTest, RemoveWithSyncDirStaysGone) {
  Durable("r", "durable");
  ASSERT_TRUE(fenv_->Remove(P("r")).ok());
  ASSERT_TRUE(fenv_->SyncDir(dir_).ok());
  ASSERT_TRUE(fenv_->SimulatePowerLoss(5).ok());
  EXPECT_FALSE(Exists("r"));
}

WalRecord Del(uint64_t lsn, VecId id) { return WalRecord{RecType::Delete, lsn, id, {}, {}}; }

TEST_F(FaultEnvTest, FailedSyncPoisonsWal) {
  const std::string path = P("wal");
  auto r = WalWriter::Create(fenv_.get(), path, 4, 1, SyncPolicy::EveryRecord);
  ASSERT_FALSE(is_error(r));
  auto w = std::get<std::unique_ptr<WalWriter>>(std::move(r));
  ASSERT_TRUE(w->Append(Del(1, 10)).ok());
  ASSERT_TRUE(w->Append(Del(2, 11)).ok());
  const uint64_t acked = fenv_->synced_size(path);
  ASSERT_GT(acked, 0u);

  fenv_->FailSyncAfter(0);
  EXPECT_FALSE(w->Append(Del(3, 12)).ok());
  EXPECT_TRUE(w->poisoned());
  EXPECT_EQ(fenv_->synced_size(path), acked);
  // The env would succeed now, but the writer must stay failed.
  EXPECT_FALSE(w->Append(Del(3, 12)).ok());
  EXPECT_FALSE(w->Sync().ok());
  EXPECT_EQ(fenv_->synced_size(path), acked);

  ASSERT_TRUE(fenv_->SimulatePowerLoss(9, false).ok());
  EXPECT_EQ(std::filesystem::file_size(path), acked);
}

TEST_F(FaultEnvTest, FailedAppendPoisonsWal) {
  auto r = WalWriter::Create(fenv_.get(), P("wal"), 4, 1, SyncPolicy::EveryRecord);
  ASSERT_FALSE(is_error(r));
  auto w = std::get<std::unique_ptr<WalWriter>>(std::move(r));
  ASSERT_TRUE(w->Append(Del(1, 10)).ok());
  fenv_->FailAppendAfter(0);
  EXPECT_FALSE(w->Append(Del(2, 11)).ok());
  EXPECT_TRUE(w->poisoned());
  EXPECT_FALSE(w->Append(Del(2, 11)).ok());
  EXPECT_FALSE(w->Sync().ok());
}

TEST_F(FaultEnvTest, FailAfterNCountsCalls) {
  std::unique_ptr<WritableFile> f;
  ASSERT_TRUE(fenv_->NewWritableFile(P("n"), &f).ok());
  fenv_->FailSyncAfter(1);
  EXPECT_TRUE(f->Sync().ok());
  EXPECT_FALSE(f->Sync().ok());
  EXPECT_TRUE(f->Sync().ok());
  fenv_->FailSyncAfter(0);
  fenv_->ResetFaults();
  EXPECT_TRUE(f->Sync().ok());
}

}  // namespace

TEST_F(FaultEnvTest, UnsyncedTruncateIsRestoredOnPowerLoss) {
  fenv_->set_truncate_loss(FaultInjectionEnv::TruncateLoss::kAlwaysRestore);
  Durable("t", Data(100, 'a'));
  ASSERT_TRUE(fenv_->Truncate(P("t"), 40).ok());
  EXPECT_EQ(Read(P("t")).size(), 40u);
  ASSERT_TRUE(fenv_->SimulatePowerLoss(1).ok());
  EXPECT_EQ(Read(P("t")), Data(100, 'a'));
}

TEST_F(FaultEnvTest, SyncedTruncateIsDurable) {
  fenv_->set_truncate_loss(FaultInjectionEnv::TruncateLoss::kAlwaysRestore);
  Durable("t", Data(100, 'a'));
  ASSERT_TRUE(fenv_->Truncate(P("t"), 40).ok());
  std::unique_ptr<WritableFile> f;
  ASSERT_TRUE(fenv_->NewAppendableFile(P("t"), &f).ok());
  ASSERT_TRUE(f->Sync().ok());
  ASSERT_TRUE(f->Close().ok());
  ASSERT_TRUE(fenv_->SimulatePowerLoss(1).ok());
  EXPECT_EQ(Read(P("t")), Data(40, 'a'));
}

TEST_F(FaultEnvTest, ReopenWithoutSyncKeepsTruncatePending) {
  fenv_->set_truncate_loss(FaultInjectionEnv::TruncateLoss::kAlwaysRestore);
  Durable("t", Data(100, 'a'));
  ASSERT_TRUE(fenv_->Truncate(P("t"), 40).ok());
  std::unique_ptr<WritableFile> f;
  ASSERT_TRUE(fenv_->NewAppendableFile(P("t"), &f).ok());
  ASSERT_TRUE(f->Close().ok());
  ASSERT_TRUE(fenv_->SimulatePowerLoss(1).ok());
  EXPECT_EQ(Read(P("t")), Data(100, 'a'));
}

TEST_F(FaultEnvTest, OTruncReopenIsNotDurableUntilSync) {
  fenv_->set_truncate_loss(FaultInjectionEnv::TruncateLoss::kAlwaysRestore);
  Durable("t", Data(100, 'a'));
  std::unique_ptr<WritableFile> f;
  ASSERT_TRUE(fenv_->NewWritableFile(P("t"), &f).ok());
  ASSERT_TRUE(f->Append(Bytes(Data(10, 'b'))).ok());
  ASSERT_TRUE(f->Close().ok());
  ASSERT_TRUE(fenv_->SimulatePowerLoss(1).ok());
  EXPECT_EQ(Read(P("t")), Data(100, 'a'));

  ASSERT_TRUE(fenv_->NewWritableFile(P("t"), &f).ok());
  ASSERT_TRUE(f->Append(Bytes(Data(10, 'b'))).ok());
  ASSERT_TRUE(f->Sync().ok());
  ASSERT_TRUE(f->Close().ok());
  ASSERT_TRUE(fenv_->SimulatePowerLoss(2).ok());
  EXPECT_EQ(Read(P("t")), Data(10, 'b'));
}

TEST_F(FaultEnvTest, RandomTruncateLossIsDeterministicAndBothOutcomesOccur) {
  bool restored = false, truncated = false;
  for (uint64_t seed = 0; seed < 32; ++seed) {
    FaultInjectionEnv env(base_.get());
    Durable("r", Data(100, 'a'));  // rewrites the file through fenv_, then use a fresh env below
    std::unique_ptr<WritableFile> f;
    ASSERT_TRUE(env.NewAppendableFile(P("r"), &f).ok());
    ASSERT_TRUE(f->Close().ok());
    ASSERT_TRUE(env.Truncate(P("r"), 40).ok());
    ASSERT_TRUE(env.SimulatePowerLoss(seed, false).ok());
    std::string got = Read(P("r"));
    ASSERT_TRUE(got == Data(100, 'a') || got == Data(40, 'a'));
    (got.size() == 100 ? restored : truncated) = true;
  }
  EXPECT_TRUE(restored);
  EXPECT_TRUE(truncated);
}

}  // namespace vecdb
