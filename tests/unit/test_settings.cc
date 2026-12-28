// The engine owns its settings: a database opens from its directory alone, keeps the values it was
// created with, and databases written by v1.0.1 (tests/fixtures) still give the same results.
#include <gtest/gtest.h>
#include <stdlib.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "core/rng.h"
#include "db/settings.h"
#include "storage/fault_env.h"
#include "storage/posix_env.h"
#include "vecdb/db.h"

using namespace vecdb;
namespace fs = std::filesystem;

namespace {

using Hits = std::vector<std::pair<VecId, float>>;

std::vector<float> MakeVec(uint64_t seed, uint32_t dim) {
  std::vector<float> v(dim);
  for (uint32_t d = 0; d < dim; ++d)
    v[d] = static_cast<float>(splitmix64(seed * 1000003 + d) >> 40) / (1 << 24);
  return v;
}

class SettingsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (fs::temp_directory_path() / "vecdb_set_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    dir_ = tmpl;
  }
  void TearDown() override { fs::remove_all(dir_); }

  std::string Db() const { return dir_ + "/db"; }
  std::string MetaPath() const { return Db() + "/" + kSettingsFile; }
  Options Full() const {
    Options o;
    o.dir = Db();
    o.dim = 6;
    o.schema.attrs = {"a", "b"};
    o.metric = Metric::Cosine;
    o.hnsw.M = 7;
    o.hnsw.M0 = 15;
    o.hnsw.ef_construction = 33;
    o.sync = SyncPolicy::None;
    return o;
  }
  Options DirOnly(Env* env = nullptr) const {
    Options o;
    o.dir = Db();
    o.env = env;
    return o;
  }
  static std::unique_ptr<VecDB> OpenOk(const Options& o) {
    auto r = VecDB::Open(o);
    EXPECT_FALSE(is_error(r)) << (is_error(r) ? std::get<Status>(r).ToString() : "");
    if (is_error(r)) return nullptr;
    return std::get<std::unique_ptr<VecDB>>(std::move(r));
  }
  static Status OpenError(const Options& o) {
    auto r = VecDB::Open(o);
    return is_error(r) ? std::get<Status>(r) : Status::OK();
  }
  // Copies a database written by v1.0.1 to Db().
  void Fixture(const std::string& name) {
    fs::remove_all(Db());
    fs::copy(std::string(VECDB_SOURCE_DIR) + "/tests/fixtures/v1.0.1/" + name, Db());
  }
  static Hits Search(VecDB& db, const std::vector<float>& q, const FilterExpr& f = True{}) {
    auto r = db.Search(q, 4, f);
    EXPECT_FALSE(is_error(r));
    return is_error(r) ? Hits{} : std::get<Hits>(std::move(r));
  }
  static void ExpectHits(const Hits& got, const Hits& want) {
    ASSERT_EQ(got.size(), want.size());
    for (size_t i = 0; i < got.size(); ++i) {
      EXPECT_EQ(got[i].first, want[i].first) << i;
      EXPECT_NEAR(got[i].second, want[i].second, 1e-5) << i;
    }
  }
  std::string dir_;
};

// What v1.0.1 itself printed for the query (2, 3, 4) with "color = 1".
const Hits kCliCosine = {{3, -0.955005f}, {5, -0.934646f}, {1, -0.845728f}, {7, -0.561159f}};
const Hits kPyCosine = {{3, 0.0449954f}, {5, 0.0653540f}, {1, 0.1542719f}, {7, 0.4388413f}};
const Hits kCliL2 = {{3, 6}, {5, 10}, {1, 21}, {7, 38}};

}  // namespace

TEST_F(SettingsTest, OpensFromTheDirectoryAlone) {
  Hits before;
  {
    auto db = OpenOk(Full());
    ASSERT_TRUE(db);
    const AttrValue at[] = {{1, 5}};
    for (uint64_t i = 0; i < 50; ++i) ASSERT_TRUE(db->Insert(i, MakeVec(i, 6), at).ok());
    before = Search(*db, MakeVec(99, 6), Eq{1, 5});
  }
  for (const bool snapshot : {false, true}) {  // WAL only, then with a snapshot
    auto db = OpenOk(DirOnly());
    ASSERT_TRUE(db);
    const Settings& s = db->settings();
    EXPECT_EQ(s.dim, 6u);
    EXPECT_EQ(s.metric, Metric::Cosine);
    EXPECT_EQ(s.schema.attrs, (std::vector<std::string>{"a", "b"}));
    EXPECT_EQ(s.hnsw.M, 7u);
    EXPECT_EQ(s.hnsw.M0, 15u);
    EXPECT_EQ(s.hnsw.ef_construction, 33u);
    EXPECT_FALSE(s.normalized);
    EXPECT_EQ(Search(*db, MakeVec(99, 6), Eq{1, 5}), before);
    if (!snapshot) {
      ASSERT_TRUE(db->Checkpoint().ok());
    }
  }
}

// 1.0.1 rebuilt the graph with whatever M the caller passed, during replay and in Compact().
TEST_F(SettingsTest, IndexSettingsAreTheOnesTheDatabaseWasCreatedWith) {
  Options o = Full();
  o.hnsw.M = 48;
  o.hnsw.M0 = 96;
  std::vector<Hits> before;
  {
    auto db = OpenOk(o);
    ASSERT_TRUE(db);
    for (uint64_t i = 0; i < 400; ++i) ASSERT_TRUE(db->Insert(i, MakeVec(i, 6), {}).ok());
    for (uint64_t q = 0; q < 20; ++q) before.push_back(Search(*db, MakeVec(1000 + q, 6)));
  }
  o.hnsw.M = 4;
  o.hnsw.M0 = 8;
  auto db = OpenOk(o);
  ASSERT_TRUE(db);
  EXPECT_EQ(db->settings().hnsw.M, 48u);
  for (uint64_t q = 0; q < 20; ++q) EXPECT_EQ(Search(*db, MakeVec(1000 + q, 6)), before[q]);
  ASSERT_TRUE(db->Compact().ok());
  db.reset();
  fs::remove(MetaPath());  // now the settings can only come from the snapshot Compact() wrote
  auto s = VecDB::ReadSettings(Db());
  ASSERT_FALSE(is_error(s));
  EXPECT_EQ(std::get<Settings>(s).hnsw.M, 48u);
  EXPECT_EQ(std::get<Settings>(s).hnsw.M0, 96u);
}

TEST_F(SettingsTest, WrongSettingsAreRefusedAndNothingIsWritten) {
  { ASSERT_TRUE(OpenOk(Full())); }
  const auto count = [&] {
    return std::distance(fs::directory_iterator(Db()), fs::directory_iterator{});
  };
  const auto files = count();
  Options dim = Full(), metric = Full(), attrs = Full();
  dim.dim = 7;
  metric.metric = Metric::InnerProduct;
  attrs.schema.attrs = {"b", "a"};
  for (const Options& o : {dim, metric, attrs})
    EXPECT_EQ(OpenError(o).code(), Status::Code::kInvalidArgument);
  EXPECT_EQ(count(), files);
}

TEST_F(SettingsTest, NoDatabaseMeansAnErrorAndNoNewFiles) {
  EXPECT_EQ(OpenError(DirOnly()).code(), Status::Code::kInvalidArgument);
  EXPECT_FALSE(fs::exists(Db()));
  fs::create_directories(Db());
  EXPECT_EQ(OpenError(DirOnly()).code(), Status::Code::kInvalidArgument);
  EXPECT_TRUE(fs::is_empty(Db()));
  auto s = VecDB::ReadSettings(Db());
  ASSERT_TRUE(is_error(s));
  EXPECT_EQ(std::get<Status>(s).code(), Status::Code::kNotFound);
}

TEST_F(SettingsTest, EmptyOrRepeatedAttributeNamesAreRefused) {
  for (const std::vector<std::string>& names :
       {std::vector<std::string>{"a", "a"}, {"a", ""}, {""}, {"x", "y", "x"}}) {
    Options o = Full();
    o.schema.attrs = names;
    EXPECT_EQ(OpenError(o).code(), Status::Code::kInvalidArgument);
  }
}

// 1.0.1 accepted them, so what it wrote must still open.
TEST_F(SettingsTest, OldDatabaseWithRepeatedNamesStillOpens) {
  fs::create_directories(Db());
  Options o = Full();
  o.schema.attrs = {"a", "a"};
  auto env = NewPosixEnv();
  {
    auto w = WalWriter::Create(env.get(), Db() + "/" + wal_segment_name(1), o.dim, 1,
                               SyncPolicy::EveryRecord, static_cast<uint16_t>(o.metric),
                               schema_crc(o.schema));
    ASSERT_FALSE(is_error(w));
  }
  { ASSERT_TRUE(OpenOk(o)); }
  auto db = OpenOk(DirOnly());
  ASSERT_TRUE(db);
  EXPECT_EQ(db->settings().schema.attrs, o.schema.attrs);
}

TEST_F(SettingsTest, CliDatabasesOf101GiveTheSameResults) {
  for (const std::string name : {"cli_cosine_wal", "cli_cosine_snap"}) {
    SCOPED_TRACE(name);
    Fixture(name);
    Options as_cosine = DirOnly(), as_ip = DirOnly();
    for (Options* o : {&as_cosine, &as_ip}) {  // the settings a caller may already pass
      o->dim = 3;
      o->schema.attrs = {"color", "year"};
    }
    as_cosine.metric = Metric::Cosine;
    as_ip.metric = Metric::InnerProduct;
    for (const Options& o : {DirOnly(), as_cosine, as_ip}) {
      auto db = OpenOk(o);
      ASSERT_TRUE(db);
      EXPECT_EQ(db->settings().metric, Metric::Cosine);
      EXPECT_TRUE(db->settings().normalized);
      EXPECT_EQ(db->settings().hnsw.M, 4u);
      ExpectHits(Search(*db, {2, 3, 4}, Eq{0, 1}), kCliCosine);
      ExpectHits(Search(*db, {20, 30, 40}, Eq{0, 1}), kCliCosine);  // length does not matter
    }
    // New vectors are normalised too, and everything survives compaction and a reopen.
    {
      auto db = OpenOk(DirOnly());
      ASSERT_TRUE(db);
      const AttrValue at[] = {{0, 1}};
      ASSERT_TRUE(db->Insert(50, std::vector<float>{200, 300, 400}, at).ok());
      ASSERT_TRUE(db->Compact().ok());
    }
    auto db = OpenOk(DirOnly());
    ASSERT_TRUE(db);
    const Hits h = Search(*db, {2, 3, 4}, Eq{0, 1});
    ASSERT_EQ(h.size(), 4u);
    EXPECT_EQ(h[0].first, 50u);
    EXPECT_NEAR(h[0].second, -1.0f, 1e-5);
    EXPECT_EQ(h[1].first, 3u);
  }
  Fixture("cli_l2");
  auto db = OpenOk(DirOnly());
  ASSERT_TRUE(db);
  EXPECT_EQ(db->settings().hnsw.M, 5u);
  ExpectHits(Search(*db, {2, 3, 4}, Eq{0, 1}), kCliL2);
}

TEST_F(SettingsTest, PythonDatabasesOf101OpenAndRecordTheirSettings) {
  Options o = DirOnly();
  o.dim = 3;
  o.metric = Metric::Cosine;
  o.schema.attrs = {"color", "year"};
  Fixture("py_cosine_snap");  // the snapshot holds every setting
  {
    auto db = OpenOk(DirOnly());
    ASSERT_TRUE(db);
    ExpectHits(Search(*db, {2, 3, 4}, Eq{0, 1}), kPyCosine);
  }
  Fixture("py_cosine_wal");  // log only: the settings are needed once, and checked
  EXPECT_EQ(OpenError(DirOnly()).code(), Status::Code::kInvalidArgument);
  Options wrong = o;
  wrong.schema.attrs = {"year", "color"};
  EXPECT_EQ(OpenError(wrong).code(), Status::Code::kInvalidArgument);
  EXPECT_FALSE(fs::exists(MetaPath()));  // a refused open records nothing
  { ASSERT_TRUE(OpenOk(o)); }
  auto db = OpenOk(DirOnly());
  ASSERT_TRUE(db);
  ExpectHits(Search(*db, {2, 3, 4}, Eq{0, 1}), kPyCosine);
}

// Every single-byte change is noticed; a lost file is replaced by the snapshot's copy.
TEST_F(SettingsTest, DamagedFileIsReportedAndTheSnapshotCanReplaceIt) {
  {
    auto db = OpenOk(Full());
    ASSERT_TRUE(db);
    ASSERT_TRUE(db->Insert(1, MakeVec(1, 6), {}).ok());
    ASSERT_TRUE(db->Checkpoint().ok());
  }
  std::ifstream f(MetaPath(), std::ios::binary);
  const std::string good((std::istreambuf_iterator<char>(f)), {});
  ASSERT_GT(good.size(), 40u);
  const auto write = [&](const std::string& bytes) {
    std::ofstream(MetaPath(), std::ios::binary | std::ios::trunc) << bytes;
  };
  for (size_t i = 0; i < good.size(); ++i) {
    std::string bad = good;
    bad[i] = static_cast<char>(bad[i] ^ 0x41);
    write(bad);
    EXPECT_EQ(OpenError(DirOnly()).code(), Status::Code::kCorruption) << "byte " << i;
    write(good.substr(0, i));
    EXPECT_EQ(OpenError(DirOnly()).code(), Status::Code::kCorruption) << "length " << i;
  }
  fs::remove(MetaPath());
  auto db = OpenOk(DirOnly());
  ASSERT_TRUE(db);
  EXPECT_EQ(db->settings().hnsw.M, 7u);
  EXPECT_EQ(db->stats().live, 1u);
  EXPECT_TRUE(fs::exists(MetaPath()));
}

// A power cut at any step of the first Open leaves either no database or one with its settings.
TEST_F(SettingsTest, PowerLossWhileCreating) {
  auto posix = NewPosixEnv();
  for (int fail_sync = 0; fail_sync <= 3; ++fail_sync)
    for (uint64_t seed = 0; seed < 8; ++seed) {
      SCOPED_TRACE("sync " + std::to_string(fail_sync) + " seed " + std::to_string(seed));
      fs::remove_all(Db());
      FaultInjectionEnv env(posix.get());
      bool acked = false;
      {
        env.FailSyncAfter(fail_sync);  // 0: settings file, 1: log header, 2: the insert
        Options o = Full();
        o.env = &env;
        o.sync = SyncPolicy::EveryRecord;
        auto r = VecDB::Open(o);
        if (!is_error(r)) acked = std::get<0>(r)->Insert(1, MakeVec(1, 6), {}).ok();
        ASSERT_TRUE(env.SimulatePowerLoss(seed).ok());
      }
      EXPECT_EQ(acked, fail_sync == 3);
      if (acked) {  // the directory alone is enough
        auto db = OpenOk(DirOnly());
        ASSERT_TRUE(db);
        EXPECT_EQ(db->stats().live, 1u);
        EXPECT_EQ(db->settings().hnsw.M, 7u);
      }
      auto db = OpenOk(Full());  // and creating it again always works
      ASSERT_TRUE(db);
      EXPECT_EQ(db->settings().hnsw.M, 7u);
    }
}
