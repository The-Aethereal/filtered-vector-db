// Regression tests for the v1.0.1 review: bad settings, bad input and a wrong schema must be
// refused before they can lose data or change results, and compaction must not change any filter
// result.
#include <gtest/gtest.h>
#include <stdlib.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

#include "core/rng.h"
#include "storage/posix_env.h"
#include "storage/wal.h"
#include "vecdb/db.h"

using namespace vecdb;
namespace fs = std::filesystem;

namespace {

constexpr uint32_t kDim = 8;
constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
constexpr float kInf = std::numeric_limits<float>::infinity();

std::vector<float> MakeVec(uint64_t seed) {
  std::vector<float> v(kDim);
  for (uint32_t d = 0; d < kDim; ++d)
    v[d] = static_cast<float>(splitmix64(seed * 1000003 + d) >> 40) / (1 << 24);
  return v;
}

class InputValidationTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (fs::temp_directory_path() / "vecdb_input_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    dir_ = tmpl;
  }
  void TearDown() override { fs::remove_all(dir_); }

  Options Opts() const {
    Options o;
    o.dir = dir_ + "/db";
    o.dim = kDim;
    o.schema.attrs = {"a", "b"};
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
  static Status::Code OpenCode(const Options& o) {
    auto r = VecDB::Open(o);
    return is_error(r) ? std::get<Status>(r).code() : Status::Code::kOk;
  }
  static std::vector<VecId> Ids(VecDB& db, const FilterExpr& f) {
    auto r = db.Search(MakeVec(1), 100, f, Strategy::Pre);
    EXPECT_FALSE(is_error(r));
    std::vector<VecId> ids;
    if (!is_error(r))
      for (const auto& h : std::get<0>(r)) ids.push_back(h.first);
    std::sort(ids.begin(), ids.end());
    return ids;
  }
  std::vector<std::pair<std::string, uintmax_t>> Listing() const {
    std::vector<std::pair<std::string, uintmax_t>> v;
    for (const auto& e : fs::directory_iterator(dir_ + "/db"))
      v.emplace_back(e.path().filename().string(), e.file_size());
    std::sort(v.begin(), v.end());
    return v;
  }

  std::string dir_;
};

}  // namespace

// These were accepted, and the database could not be opened again after two checkpoints.
TEST_F(InputValidationTest, OpenRefusesHnswParamsASnapshotCannotHold) {
  struct P {
    uint32_t M, M0, efc;
  };
  for (const P p : {P{0, 2, 50}, P{1, 2, 50}, P{1025, 2050, 50}, P{16, 15, 50}, P{16, 4097, 50},
                    P{16, 32, 0}}) {
    Options o = Opts();
    o.hnsw.M = p.M;
    o.hnsw.M0 = p.M0;
    o.hnsw.ef_construction = p.efc;
    EXPECT_EQ(OpenCode(o), Status::Code::kInvalidArgument) << p.M << "/" << p.M0 << "/" << p.efc;
    EXPECT_FALSE(fs::exists(o.dir));  // nothing created
  }
}

// Every limit value that Open accepts must survive checkpoints and a reopen.
TEST_F(InputValidationTest, ExtremeAcceptedHnswParamsSurviveCheckpoints) {
  struct P {
    uint32_t M, M0;
  };
  for (const P p : {P{2, 2}, P{2, 4}, P{16, 4096}, P{1024, 1024}, P{1024, 4096}}) {
    Options o = Opts();
    o.dir = dir_ + "/m" + std::to_string(p.M) + "_" + std::to_string(p.M0);
    o.hnsw.M = p.M;
    o.hnsw.M0 = p.M0;
    {
      auto db = OpenOk(o);
      ASSERT_NE(db, nullptr);
      for (uint64_t c = 0; c < 3; ++c) {
        for (uint64_t i = 1; i <= 20; ++i)
          ASSERT_TRUE(db->Insert(c * 20 + i, MakeVec(c * 20 + i), {}).ok());
        ASSERT_TRUE(db->Checkpoint().ok());
      }
    }
    auto db = OpenOk(o);
    ASSERT_NE(db, nullptr);
    EXPECT_EQ(db->stats().live, 60u) << p.M << "/" << p.M0;
  }
}

TEST_F(InputValidationTest, NonFiniteVectorsAreRefusedAndNotLogged) {
  auto db = OpenOk(Opts());
  ASSERT_NE(db, nullptr);
  for (const float bad : {kNan, kInf, -kInf, 1e25f, -1e25f})  // 1e25^2 overflows a float
    for (const size_t at : {size_t{0}, size_t{kDim - 1}}) {
      auto v = MakeVec(5);
      v[at] = bad;
      EXPECT_EQ(db->Insert(99, v, {}).code(), Status::Code::kInvalidArgument);
      auto r = db->Search(v, 1, True{});
      ASSERT_TRUE(is_error(r));
      EXPECT_EQ(std::get<Status>(r).code(), Status::Code::kInvalidArgument);
    }
  auto large = MakeVec(6);  // large but usable values stay allowed
  large[0] = 1e18f;
  EXPECT_TRUE(db->Insert(1000, large, {}).ok());
  ASSERT_TRUE(db->Remove(1000).ok());
  // The refusals neither poison the database nor reach the log.
  for (uint64_t i = 1; i <= 200; ++i) ASSERT_TRUE(db->Insert(i, MakeVec(i), {}).ok());
  db.reset();
  db = OpenOk(Opts());
  ASSERT_NE(db, nullptr);
  EXPECT_EQ(db->stats().nodes, 201u);  // 200 + the removed large one
  for (uint64_t i = 1; i <= 200; ++i) {
    auto r = db->Search(MakeVec(i), 1, True{}, Strategy::Pre);
    ASSERT_FALSE(is_error(r));
    ASSERT_EQ(std::get<0>(r).size(), 1u);
    EXPECT_EQ(std::get<0>(r)[0].first, i);
  }
}

// Swapped, renamed, missing or extra attribute names, from the WAL alone and from a snapshot.
TEST_F(InputValidationTest, ReopenWithOtherAttributeNamesIsRefused) {
  for (const bool snapshot : {false, true}) {
    fs::remove_all(dir_ + "/db");
    {
      auto db = OpenOk(Opts());
      ASSERT_NE(db, nullptr);
      const AttrValue av[] = {{0, 1}, {1, 2}};
      for (uint64_t i = 1; i <= 10; ++i) ASSERT_TRUE(db->Insert(i, MakeVec(i), av).ok());
      if (snapshot) {
        ASSERT_TRUE(db->Checkpoint().ok());
      }
    }
    const auto files = Listing();
    for (const std::vector<std::string>& names :
         {std::vector<std::string>{"b", "a"}, {"a", "c"}, {"a"}, {"a", "b", "c"}, {"ab", ""}}) {
      Options o = Opts();
      o.schema.attrs = names;
      EXPECT_EQ(OpenCode(o), Status::Code::kInvalidArgument) << names[0] << " " << snapshot;
      EXPECT_EQ(Listing(), files);  // nothing touched
    }
    auto db = OpenOk(Opts());
    ASSERT_NE(db, nullptr);
    EXPECT_EQ(Ids(*db, Eq{1, 2}).size(), 10u);
  }
}

// A WAL written by 1.0.0 (header version 2) has no attribute names: it must still open.
TEST_F(InputValidationTest, Version2WalStillOpens) {
  fs::create_directories(dir_ + "/db");
  auto env = NewPosixEnv();
  {
    auto w = WalWriter::Create(env.get(), dir_ + "/db/" + wal_segment_name(1), kDim, 1,
                               SyncPolicy::EveryRecord, static_cast<uint16_t>(Metric::L2));
    ASSERT_FALSE(is_error(w));
    ASSERT_TRUE(std::get<std::unique_ptr<WalWriter>>(w)
                    ->Append({RecType::Insert, 1, 7, MakeVec(7), {{0, 3}}})
                    .ok());
  }
  auto db = OpenOk(Opts());
  ASSERT_NE(db, nullptr);
  EXPECT_EQ(Ids(*db, Eq{0, 3}), std::vector<VecId>{7});
}

// A vector with a NaN that 1.0.0 accepted must not make the database unopenable.
TEST_F(InputValidationTest, NanAlreadyInAnOldWalStillOpensAndCanBeRemoved) {
  fs::create_directories(dir_ + "/db");
  auto env = NewPosixEnv();
  {
    auto w = WalWriter::Create(env.get(), dir_ + "/db/" + wal_segment_name(1), kDim, 1,
                               SyncPolicy::EveryRecord, static_cast<uint16_t>(Metric::L2));
    ASSERT_FALSE(is_error(w));
    auto& wr = *std::get<std::unique_ptr<WalWriter>>(w);
    ASSERT_TRUE(wr.Append({RecType::Insert, 1, 1, std::vector<float>(kDim, kNan), {}}).ok());
    for (uint64_t i = 2; i <= 50; ++i)
      ASSERT_TRUE(wr.Append({RecType::Insert, i, i, MakeVec(i), {}}).ok());
  }
  auto db = OpenOk(Opts());
  ASSERT_NE(db, nullptr);
  EXPECT_EQ(db->stats().live, 50u);
  ASSERT_TRUE(db->Remove(1).ok());
  ASSERT_TRUE(db->Compact().ok());
  for (uint64_t i = 2; i <= 50; ++i) {
    auto r = db->Search(MakeVec(i), 1, True{});
    ASSERT_FALSE(is_error(r));
    ASSERT_EQ(std::get<0>(r).size(), 1u);
    EXPECT_EQ(std::get<0>(r)[0].first, i);
  }
}

// Unset attributes used to become an explicit 0, so "a = 0" matched more vectors after Compact().
TEST_F(InputValidationTest, CompactKeepsUnsetAttributesUnset) {
  auto db = OpenOk(Opts());
  ASSERT_NE(db, nullptr);
  for (uint64_t i = 1; i <= 40; ++i) {
    std::vector<AttrValue> av;
    if (i % 4 == 1) av = {{0, 0}};
    if (i % 4 == 2) av = {{1, 0}};
    if (i % 4 == 3) av = {{0, 5}, {1, 0}};
    ASSERT_TRUE(db->Insert(i, MakeVec(i), av).ok());
  }
  for (uint64_t i = 1; i <= 8; ++i) ASSERT_TRUE(db->Remove(i).ok());
  const std::vector<FilterExpr> filters = {Eq{0, 0}, Eq{1, 0}, Eq{0, 5}, Range{0, 0, 100},
                                           In{1, {0, 7}}};
  std::vector<std::vector<VecId>> before;
  for (const auto& f : filters) before.push_back(Ids(*db, f));
  EXPECT_EQ(before[0].size(), 8u);
  ASSERT_TRUE(db->Compact().ok());
  for (size_t i = 0; i < filters.size(); ++i) EXPECT_EQ(Ids(*db, filters[i]), before[i]) << i;
  db.reset();
  db = OpenOk(Opts());
  ASSERT_NE(db, nullptr);
  for (size_t i = 0; i < filters.size(); ++i) EXPECT_EQ(Ids(*db, filters[i]), before[i]) << i;
}
