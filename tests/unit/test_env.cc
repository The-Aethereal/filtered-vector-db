#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "storage/posix_env.h"
#include "storage/recording_env.h"

namespace vecdb {
namespace {

std::span<const std::byte> Bytes(const std::string& s) {
  return {reinterpret_cast<const std::byte*>(s.data()), s.size()};
}

uint64_t Mix(uint64_t i) {
  uint64_t z = i + 0x9E3779B97F4A7C15ULL;
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
  return z ^ (z >> 31);
}

class EnvTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (std::filesystem::temp_directory_path() / "vecdb_env_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    dir_ = tmpl;
    env_ = NewPosixEnv();
  }
  void TearDown() override {
    std::error_code ec;
    std::filesystem::remove_all(dir_, ec);
  }
  std::string P(const std::string& name) const { return dir_ + "/" + name; }

  void WriteFile(const std::string& name, const std::string& content) {
    std::unique_ptr<WritableFile> f;
    ASSERT_TRUE(env_->NewWritableFile(P(name), &f).ok());
    ASSERT_TRUE(f->Append(Bytes(content)).ok());
    ASSERT_TRUE(f->Sync().ok());
    ASSERT_TRUE(f->Close().ok());
  }
  std::string ReadAll(const std::string& name) {
    std::unique_ptr<SequentialFile> f;
    EXPECT_TRUE(env_->NewSequentialFile(P(name), &f).ok());
    std::string out(1 << 20, '\0');
    size_t n = 0;
    EXPECT_TRUE(f->Read({reinterpret_cast<std::byte*>(out.data()), out.size()}, &n).ok());
    out.resize(n);
    return out;
  }

  std::string dir_;
  std::unique_ptr<Env> env_;
};

TEST_F(EnvTest, WriteSyncReopenReadsSameBytes) {
  std::string data(100 * 1000, '\0');
  for (size_t i = 0; i < data.size(); ++i) data[i] = static_cast<char>(Mix(i) >> 24);
  std::unique_ptr<WritableFile> w;
  ASSERT_TRUE(env_->NewWritableFile(P("f"), &w).ok());
  ASSERT_TRUE(w->Append(Bytes(data.substr(0, 1))).ok());
  ASSERT_TRUE(w->Append(Bytes(data.substr(1, 40000))).ok());
  ASSERT_TRUE(w->Append(Bytes(data.substr(40001))).ok());
  ASSERT_TRUE(w->Sync().ok());
  ASSERT_TRUE(w->Close().ok());
  ASSERT_TRUE(w->Close().ok());  // idempotent

  EXPECT_EQ(env_->FileSize(P("f")), data.size());
  std::unique_ptr<SequentialFile> r;
  ASSERT_TRUE(env_->NewSequentialFile(P("f"), &r).ok());
  std::vector<std::byte> buf(data.size() + 4096);
  size_t n = 0;
  ASSERT_TRUE(r->Read(buf, &n).ok());
  ASSERT_EQ(n, data.size());
  EXPECT_EQ(std::memcmp(buf.data(), data.data(), n), 0);
  ASSERT_TRUE(r->Read(buf, &n).ok());
  EXPECT_EQ(n, 0u);

  std::unique_ptr<WritableFile> a;
  ASSERT_TRUE(env_->NewAppendableFile(P("f"), &a).ok());
  ASSERT_TRUE(a->Append(Bytes("tail")).ok());
  ASSERT_TRUE(a->Close().ok());
  EXPECT_EQ(env_->FileSize(P("f")), data.size() + 4);
  EXPECT_EQ(ReadAll("f").substr(data.size()), "tail");
}

TEST_F(EnvTest, RenameOverExisting) {
  WriteFile("a", "old");
  WriteFile("b", "new");
  ASSERT_TRUE(env_->Rename(P("b"), P("a")).ok());
  EXPECT_EQ(ReadAll("a"), "new");
  std::vector<std::string> names;
  ASSERT_TRUE(env_->List(dir_, &names).ok());
  EXPECT_EQ(names, (std::vector<std::string>{"a"}));
}

TEST_F(EnvTest, SyncDirWorks) {
  EXPECT_TRUE(env_->SyncDir(dir_).ok());
  EXPECT_FALSE(env_->SyncDir(P("no_such_dir")).ok());
}

TEST_F(EnvTest, TruncateListRemoveFileSize) {
  WriteFile("c", "0123456789");
  WriteFile("a", "x");
  WriteFile("b", "yy");
  ASSERT_TRUE(env_->Truncate(P("c"), 4).ok());
  EXPECT_EQ(env_->FileSize(P("c")), 4u);
  EXPECT_EQ(ReadAll("c"), "0123");

  std::vector<std::string> names;
  ASSERT_TRUE(env_->List(dir_, &names).ok());
  EXPECT_EQ(names, (std::vector<std::string>{"a", "b", "c"}));

  ASSERT_TRUE(env_->Remove(P("b")).ok());
  ASSERT_TRUE(env_->List(dir_, &names).ok());
  EXPECT_EQ(names, (std::vector<std::string>{"a", "c"}));

  EXPECT_FALSE(env_->Remove(P("b")).ok());
  EXPECT_FALSE(env_->Truncate(P("missing"), 1).ok());
  EXPECT_FALSE(env_->Rename(P("missing"), P("z")).ok());
  EXPECT_FALSE(env_->List(P("missing_dir"), &names).ok());
  EXPECT_EQ(env_->FileSize(P("missing")), 0u);
  std::unique_ptr<SequentialFile> r;
  EXPECT_FALSE(env_->NewSequentialFile(P("missing"), &r).ok());
}

TEST_F(EnvTest, StreamsALargeFileIntoCallerBuffer) {
  constexpr size_t kTotal = size_t{40} << 20;
  constexpr size_t kWriteChunk = size_t{8} << 20;
  constexpr size_t kReadBuf = (size_t{7} << 20) + 8;  // not a divisor: a short last read
  const std::string path = P("big");

  {
    std::unique_ptr<WritableFile> w;
    ASSERT_TRUE(env_->NewWritableFile(path, &w).ok());
    std::vector<uint64_t> chunk(kWriteChunk / 8);
    for (size_t off = 0; off < kTotal; off += kWriteChunk) {
      const uint64_t base = off / 8;
      for (size_t i = 0; i < chunk.size(); ++i) chunk[i] = Mix(base + i);
      ASSERT_TRUE(w->Append({reinterpret_cast<const std::byte*>(chunk.data()), kWriteChunk}).ok());
    }
    ASSERT_TRUE(w->Close().ok());
  }
  ASSERT_EQ(env_->FileSize(path), kTotal);

  std::unique_ptr<SequentialFile> r;
  ASSERT_TRUE(env_->NewSequentialFile(path, &r).ok());
  std::vector<uint64_t> buf(kReadBuf / 8);
  size_t total = 0;
  while (true) {
    size_t n = 0;
    ASSERT_TRUE(r->Read({reinterpret_cast<std::byte*>(buf.data()), kReadBuf}, &n).ok());
    if (n == 0) break;
    ASSERT_EQ(n % 8, 0u);
    const uint64_t base = total / 8;
    for (size_t i = 0; i < n / 8; ++i) {
      if (buf[i] != Mix(base + i)) {
        FAIL() << "mismatch at word " << base + i;
      }
    }
    total += n;
  }
  EXPECT_EQ(total, kTotal);
  ASSERT_TRUE(env_->Remove(path).ok());
}

TEST_F(EnvTest, RecordingEnvLogsEveryCallInOrder) {
  RecordingEnv rec(env_.get());
  const std::string f = P("w"), g = P("g");
  std::unique_ptr<WritableFile> w;
  ASSERT_TRUE(rec.NewWritableFile(f, &w).ok());
  ASSERT_TRUE(w->Append(Bytes("0123456789")).ok());
  ASSERT_TRUE(w->Append(Bytes("abcde")).ok());
  ASSERT_TRUE(w->Sync().ok());
  ASSERT_TRUE(w->Close().ok());
  ASSERT_TRUE(rec.Rename(f, g).ok());
  ASSERT_TRUE(rec.SyncDir(dir_).ok());
  std::unique_ptr<SequentialFile> r;
  ASSERT_TRUE(rec.NewSequentialFile(g, &r).ok());
  std::vector<std::byte> buf(100);
  size_t n = 0;
  ASSERT_TRUE(r->Read(buf, &n).ok());
  EXPECT_EQ(n, 15u);
  std::vector<std::string> names;
  ASSERT_TRUE(rec.List(dir_, &names).ok());
  EXPECT_EQ(rec.FileSize(g), 15u);
  ASSERT_TRUE(rec.Truncate(g, 3).ok());
  ASSERT_TRUE(rec.Remove(g).ok());

  const std::vector<std::string> expected = {"NewWritableFile " + f, "Append " + f + " 10",
                                             "Append " + f + " 5",   "Sync " + f,
                                             "Close " + f,           "Rename " + f + " " + g,
                                             "SyncDir " + dir_,      "NewSequentialFile " + g,
                                             "Read " + g + " 100",   "List " + dir_,
                                             "FileSize " + g,        "Truncate " + g + " 3",
                                             "Remove " + g};
  EXPECT_EQ(rec.calls(), expected);
  rec.clear();
  EXPECT_TRUE(rec.calls().empty());
}

}  // namespace
}  // namespace vecdb
