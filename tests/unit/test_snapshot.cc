#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "index/hnsw.h"
#include "meta/metadata_store.h"
#include "storage/fault_env.h"
#include "storage/posix_env.h"
#include "storage/recording_env.h"
#include "storage/snapshot.h"

namespace vecdb {
namespace {

std::span<const std::byte> Bytes(const std::string& s) {
  return {reinterpret_cast<const std::byte*>(s.data()), s.size()};
}

std::string Slurp(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), {});
}

void Spit(const std::string& path, const std::string& s) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  f << s;
}

class SnapshotTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (std::filesystem::temp_directory_path() / "vecdb_snap_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    dir_ = tmpl;
    env_ = NewPosixEnv();
  }
  void TearDown() override {
    std::error_code ec;
    std::filesystem::remove_all(dir_, ec);
  }
  std::string Snap(uint64_t lsn) const {
    char buf[40];
    std::snprintf(buf, sizeof buf, "/snap-%020llu.bin", static_cast<unsigned long long>(lsn));
    return dir_ + buf;
  }
  std::vector<std::string> SnapFiles() const {
    std::vector<std::string> out;
    for (const auto& e : std::filesystem::directory_iterator(dir_))
      if (e.path().filename().string().rfind("snap-", 0) == 0) out.push_back(e.path().string());
    return out;
  }
  // Commits `w` into a fresh directory-local file and returns its path.
  std::string Commit(SectionWriter& w, uint64_t lsn) {
    EXPECT_TRUE(w.commit(env_.get(), dir_, lsn).ok());
    return Snap(lsn);
  }

  std::string dir_;
  std::unique_ptr<Env> env_;
};

TEST_F(SnapshotTest, SectionRoundTrip) {
  SectionWriter w;
  const std::string a = "hello", b(100000, 'x'), c;
  w.add(7, Bytes(a));
  w.add(3, Bytes(b));  // added out of order; stored by ascending id
  w.add(9, Bytes(c));  // empty section
  const std::string path = Commit(w, 42);

  auto r = SectionReader::open(env_.get(), path);
  ASSERT_FALSE(is_error(r));
  auto rd = std::get<SectionReader>(std::move(r));
  EXPECT_EQ(rd.last_lsn(), 42u);
  EXPECT_EQ(rd.size(3), b.size());
  EXPECT_EQ(rd.size(7), a.size());
  EXPECT_EQ(rd.size(9), 0u);
  EXPECT_EQ(rd.size(99), 0u);
  EXPECT_FALSE(rd.has(99));

  std::string got(a.size(), 0), gotb(b.size(), 0);
  ASSERT_TRUE(rd.read(3, std::as_writable_bytes(std::span<char>(gotb))).ok());
  ASSERT_TRUE(rd.read(7, std::as_writable_bytes(std::span<char>(got))).ok());
  EXPECT_EQ(got, a);
  EXPECT_EQ(gotb, b);
  EXPECT_TRUE(rd.read(9, {}).ok());
  // Going backwards reopens the file.
  ASSERT_TRUE(rd.read(3, std::as_writable_bytes(std::span<char>(gotb))).ok());
  EXPECT_EQ(rd.read(99, {}).code(), Status::Code::kNotFound);
  std::string small(2, 0);
  EXPECT_EQ(rd.read(7, std::as_writable_bytes(std::span<char>(small))).code(),
            Status::Code::kInvalidArgument);
}

TEST_F(SnapshotTest, DuplicateIdIsRejected) {
  SectionWriter w;
  w.add(1, Bytes("a"));
  w.add(1, Bytes("b"));
  EXPECT_EQ(w.commit(env_.get(), dir_, 1).code(), Status::Code::kInvalidArgument);
  EXPECT_TRUE(SnapFiles().empty());
}

TEST_F(SnapshotTest, FlippedSectionByteIsCorruptionOnRead) {
  SectionWriter w;
  w.add(1, Bytes(std::string(1000, 'a')));
  w.add(2, Bytes(std::string(1000, 'b')));
  const std::string path = Commit(w, 1);
  std::string file = Slurp(path);
  file[file.size() - 10] ^= 0x01;  // inside section 2
  Spit(path, file);

  auto r = SectionReader::open(env_.get(), path);  // header is still fine
  ASSERT_FALSE(is_error(r));
  auto rd = std::get<SectionReader>(std::move(r));
  std::string buf(1000, 0);
  EXPECT_TRUE(rd.read(1, std::as_writable_bytes(std::span<char>(buf))).ok());
  EXPECT_EQ(rd.read(2, std::as_writable_bytes(std::span<char>(buf))).code(),
            Status::Code::kCorruption);
}

TEST_F(SnapshotTest, FlippedHeaderOrTableByteFailsOpen) {
  SectionWriter w;
  w.add(1, Bytes(std::string(100, 'a')));
  const std::string path = Commit(w, 1);
  const std::string good = Slurp(path);
  for (size_t pos : {size_t{0}, size_t{9}, size_t{17}, size_t{26}, size_t{40}}) {
    std::string bad = good;
    bad[pos] ^= 0x40;
    Spit(path, bad);
    auto r = SectionReader::open(env_.get(), path);
    ASSERT_TRUE(is_error(r)) << "flipped byte " << pos;
    EXPECT_EQ(std::get<Status>(r).code(), Status::Code::kCorruption) << "byte " << pos;
  }
  Spit(path, good.substr(0, good.size() - 1));  // truncated
  auto r = SectionReader::open(env_.get(), path);
  ASSERT_TRUE(is_error(r));
  EXPECT_EQ(std::get<Status>(r).code(), Status::Code::kCorruption);
}

TEST_F(SnapshotTest, MissingFileIsNotFound) {
  auto r = SectionReader::open(env_.get(), dir_ + "/nope.bin");
  ASSERT_TRUE(is_error(r));
  EXPECT_EQ(std::get<Status>(r).code(), Status::Code::kNotFound);
}

TEST_F(SnapshotTest, CommitCallOrder) {
  RecordingEnv rec(env_.get());
  SectionWriter w;
  w.add(1, Bytes("abc"));
  ASSERT_TRUE(w.commit(&rec, dir_, 5).ok());
  const std::string tmp = dir_ + "/snap.tmp";
  const std::vector<std::string> want = {
      "NewWritableFile " + tmp, "Append " + tmp + " " + std::to_string(24 + 24 + 4),
      "Append " + tmp + " 3",   "Sync " + tmp,
      "Close " + tmp,           "Rename " + tmp + " " + Snap(5),
      "SyncDir " + dir_};
  EXPECT_EQ(rec.calls(), want);
}

TEST_F(SnapshotTest, CommitSurvivesPowerLoss) {
  FaultInjectionEnv fenv(env_.get());
  SectionWriter w;
  w.add(1, Bytes(std::string(5000, 'q')));
  ASSERT_TRUE(w.commit(&fenv, dir_, 9).ok());
  ASSERT_TRUE(fenv.SimulatePowerLoss(1).ok());
  auto r = SectionReader::open(env_.get(), Snap(9));
  ASSERT_FALSE(is_error(r));
  auto rd = std::get<SectionReader>(std::move(r));
  std::string buf(5000, 0);
  EXPECT_TRUE(rd.read(1, std::as_writable_bytes(std::span<char>(buf))).ok());
  EXPECT_EQ(buf, std::string(5000, 'q'));
}

TEST_F(SnapshotTest, FailedSyncLeavesNoSnapshot) {
  FaultInjectionEnv fenv(env_.get());
  SectionWriter w;
  w.add(1, Bytes(std::string(5000, 'q')));
  fenv.FailSyncAfter(0);
  EXPECT_FALSE(w.commit(&fenv, dir_, 9).ok());
  ASSERT_TRUE(fenv.SimulatePowerLoss(1).ok());
  EXPECT_TRUE(SnapFiles().empty());
}

// ---- HnswIndex ----

std::vector<float> RandomVecs(size_t n, uint32_t dim, uint64_t seed) {
  std::mt19937_64 rng(seed);
  std::normal_distribution<float> g;
  std::vector<float> v(n * dim);
  for (auto& x : v) x = g(rng);
  return v;
}

std::string SaveHnsw(Env* env, const std::string& dir, const HnswIndex& idx, uint64_t lsn) {
  SectionWriter w;
  idx.save(w);
  EXPECT_TRUE(w.commit(env, dir, lsn).ok());
  char buf[40];
  std::snprintf(buf, sizeof buf, "/snap-%020llu.bin", static_cast<unsigned long long>(lsn));
  return dir + buf;
}

std::unique_ptr<HnswIndex> LoadHnsw(Env* env, const std::string& path) {
  auto r = SectionReader::open(env, path);
  EXPECT_FALSE(is_error(r));
  auto rd = std::get<SectionReader>(std::move(r));
  auto idx = HnswIndex::load(rd);
  EXPECT_FALSE(is_error(idx));
  return std::get<std::unique_ptr<HnswIndex>>(std::move(idx));
}

TEST_F(SnapshotTest, HnswRoundTripIsByteIdenticalAndSearchesMatch) {
  constexpr uint32_t kDim = 16;
  constexpr size_t kN = 5000, kMore = 100;
  HnswParams p;
  p.ef_construction = 40;
  const auto data = RandomVecs(kN + kMore, kDim, 1);
  HnswIndex orig(kDim, p, l2_sq(detect_simd()), kN + kMore);
  for (size_t i = 0; i < kN; ++i) orig.insert(data.data() + i * kDim);

  // Same last_lsn each time, so identical bytes means identical content.
  const std::string f1 = SaveHnsw(env_.get(), dir_, orig, 1);
  const std::string bytes1 = Slurp(f1);
  auto loaded = LoadHnsw(env_.get(), f1);
  ASSERT_NE(loaded, nullptr);
  EXPECT_EQ(bytes1, Slurp(SaveHnsw(env_.get(), dir_, *loaded, 1)));

  EXPECT_EQ(loaded->size(), orig.size());
  EXPECT_EQ(loaded->entry_point(), orig.entry_point());
  EXPECT_EQ(loaded->max_level(), orig.max_level());
  const auto queries = RandomVecs(50, kDim, 2);
  auto all = [](NodeId) { return true; };
  for (size_t q = 0; q < 50; ++q) {
    const auto a = orig.search(queries.data() + q * kDim, 10, 50, all, FilterMode::Strict);
    const auto b = loaded->search(queries.data() + q * kDim, 10, 50, all, FilterMode::Strict);
    ASSERT_EQ(a.size(), b.size());
    for (size_t i = 0; i < a.size(); ++i) {
      EXPECT_EQ(a[i].id, b[i].id);
      EXPECT_EQ(a[i].dist, b[i].dist);
    }
  }

  // Insert() right after load builds the same graph as inserting into the original.
  for (size_t i = kN; i < kN + kMore; ++i) {
    orig.insert(data.data() + i * kDim);
    loaded->insert(data.data() + i * kDim);
  }
  EXPECT_EQ(loaded->size(), kN + kMore);
  const std::string g1 = Slurp(SaveHnsw(env_.get(), dir_, orig, 1));
  const std::string g2 = Slurp(SaveHnsw(env_.get(), dir_, *loaded, 1));
  EXPECT_EQ(g1, g2);
}

TEST_F(SnapshotTest, HnswEmptyIndexRoundTrip) {
  HnswIndex empty(8, HnswParams{}, l2_sq(detect_simd()), 10);
  const std::string f1 = SaveHnsw(env_.get(), dir_, empty, 1);
  const std::string bytes1 = Slurp(f1);
  auto loaded = LoadHnsw(env_.get(), f1);
  ASSERT_NE(loaded, nullptr);
  EXPECT_EQ(loaded->size(), 0u);
  EXPECT_EQ(loaded->max_level(), -1);
  const std::vector<float> v(8, 1.0f);
  EXPECT_EQ(loaded->insert(v.data()), 0u);
  EXPECT_EQ(loaded->size(), 1u);
  EXPECT_EQ(bytes1, Slurp(SaveHnsw(env_.get(), dir_, empty, 1)));
}

TEST_F(SnapshotTest, HnswLoadWithoutSectionsFails) {
  SectionWriter w;
  w.add(1, Bytes("x"));
  auto r = SectionReader::open(env_.get(), Commit(w, 1));
  ASSERT_FALSE(is_error(r));
  auto rd = std::get<SectionReader>(std::move(r));
  auto idx = HnswIndex::load(rd);
  ASSERT_TRUE(is_error(idx));
  EXPECT_EQ(std::get<Status>(idx).code(), Status::Code::kNotFound);
}

// ---- MetadataStore ----

TEST_F(SnapshotTest, MetadataRoundTripIsByteIdenticalAndFiltersMatch) {
  MetadataStore store(Schema{{"sel", "category", "day"}});
  std::mt19937 gen(7);
  auto rng = [&](uint32_t m) { return static_cast<uint32_t>(gen() % m); };
  roaring::Roaring live;
  for (uint32_t i = 0; i < 3000; ++i) {
    AttrValue av[3] = {{0, rng(100)}, {1, rng(7)}, {2, rng(365)}};
    store.put(i, av);
    if (i % 10 != 0) live.add(i);
  }
  AttrValue upd[1] = {{1, 99}};  // overwrite: moves a node between bitmaps
  store.put(5, upd);

  SectionWriter w1;
  store.save(w1);
  ASSERT_TRUE(w1.commit(env_.get(), dir_, 1).ok());
  const std::string bytes1 = Slurp(Snap(1));
  auto r = SectionReader::open(env_.get(), Snap(1));
  ASSERT_FALSE(is_error(r));
  auto rd = std::get<SectionReader>(std::move(r));
  auto loaded = MetadataStore::load(rd);
  ASSERT_FALSE(is_error(loaded));
  auto st = std::get<std::unique_ptr<MetadataStore>>(std::move(loaded));
  SectionWriter w2;
  st->save(w2);
  ASSERT_TRUE(w2.commit(env_.get(), dir_, 1).ok());
  EXPECT_EQ(bytes1, Slurp(Snap(1)));

  const auto and_ = std::make_shared<const And>(And{{Eq{1, 3}, Range{2, 10, 200}}});
  const auto not_ = std::make_shared<const Not>(Not{Eq{0, 5}});
  const auto or_ = std::make_shared<const Or>(Or{{Eq{1, 99}, In{0, {1, 2, 3}}, not_}});
  for (const FilterExpr& f :
       {FilterExpr{Eq{0, 42}}, FilterExpr{In{1, {1, 2}}}, FilterExpr{Range{2, 100, 120}},
        FilterExpr{and_}, FilterExpr{or_}, FilterExpr{not_}, FilterExpr{True{}}}) {
    EXPECT_TRUE(store.eval(f, live) == st->eval(f, live));
  }
  EXPECT_EQ(st->get(5, 1), 99u);
  EXPECT_EQ(st->get(100, 2), store.get(100, 2));
}

}  // namespace
}  // namespace vecdb
