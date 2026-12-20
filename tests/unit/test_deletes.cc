// Day 11 (B): tombstones and deletes through the VecDB facade.
#include <gtest/gtest.h>
#include <stdlib.h>

#include <algorithm>
#include <filesystem>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

#include "core/rng.h"
#include "vecdb/db.h"

using namespace vecdb;
namespace fs = std::filesystem;

namespace {

using Hits = std::vector<std::pair<VecId, float>>;
constexpr uint32_t kDim = 8;
constexpr uint32_t kN = 1500;

std::vector<float> RandVec(uint64_t seed) {
  std::vector<float> v(kDim);
  for (uint32_t d = 0; d < kDim; ++d) {
    const uint64_t x = splitmix64(seed * 1000003 + d);
    v[d] = static_cast<float>(x >> 40) / static_cast<float>(1 << 24);
  }
  return v;
}

float L2(const std::vector<float>& a, const std::vector<float>& b) {
  float s = 0;
  for (uint32_t i = 0; i < kDim; ++i) s += (a[i] - b[i]) * (a[i] - b[i]);
  return s;
}

class DeletesTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (fs::temp_directory_path() / "vecdb_del_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    dir_ = tmpl;
  }
  void TearDown() override { fs::remove_all(dir_); }

  Options Opts() const {
    Options o;
    o.dir = dir_ + "/db";
    o.dim = kDim;
    o.schema.attrs = {"a"};
    o.hnsw.ef_construction = 100;
    o.sync = SyncPolicy::None;
    return o;
  }
  std::unique_ptr<VecDB> OpenOk() const {
    auto r = VecDB::Open(Opts());
    EXPECT_FALSE(is_error(r));
    if (is_error(r)) return nullptr;
    return std::get<std::unique_ptr<VecDB>>(std::move(r));
  }
  static void Fill(VecDB& db) {
    for (uint32_t i = 0; i < kN; ++i) {
      AttrValue at[] = {{0, i % 3}};
      ASSERT_TRUE(db.Insert(i, RandVec(i), at).ok());
    }
  }
  // Deterministic ~30% of ids.
  static bool Doomed(uint32_t i) { return splitmix64(i + 77) % 10 < 3; }

  std::string dir_;
};

const Strategy kAll[] = {Strategy::Pre, Strategy::Post, Strategy::TraverseStrict,
                         Strategy::TraversePermissive, Strategy::Auto};

// Checks that no deleted id is returned and measures recall@10 vs brute force over live ids.
void CheckSearches(VecDB& db, const std::vector<bool>& alive, uint32_t nq, bool filtered) {
  for (Strategy s : kAll) {
    size_t hit = 0, want = 0;
    for (uint32_t qi = 0; qi < nq; ++qi) {
      const auto q = RandVec(100000 + qi);
      const FilterExpr f = filtered ? FilterExpr{Eq{0, qi % 3}} : FilterExpr{True{}};
      std::vector<std::pair<float, VecId>> truth;
      for (uint32_t i = 0; i < kN; ++i)
        if (alive[i] && (!filtered || i % 3 == qi % 3)) truth.emplace_back(L2(q, RandVec(i)), i);
      std::sort(truth.begin(), truth.end());
      if (truth.size() > 10) truth.resize(10);
      auto r = db.Search(q, 10, f, s);
      ASSERT_FALSE(is_error(r));
      const Hits& h = std::get<Hits>(r);
      std::set<VecId> got;
      for (auto& [id, d] : h) {
        ASSERT_TRUE(alive[id]) << "deleted id returned: " << id;
        if (filtered) {
          ASSERT_EQ(id % 3, qi % 3);
        }
        got.insert(id);
      }
      for (auto& [d, id] : truth) hit += got.count(id);
      want += truth.size();
    }
    EXPECT_GE(static_cast<double>(hit) / static_cast<double>(want), 0.90)
        << "strategy " << static_cast<int>(s) << " filtered=" << filtered;
  }
}

TEST_F(DeletesTest, ThirtyPercentNeverReturnedAndRecall) {
  auto db = OpenOk();
  ASSERT_TRUE(db);
  Fill(*db);
  std::vector<bool> alive(kN, true);
  for (uint32_t i = 0; i < kN; ++i)
    if (Doomed(i)) {
      ASSERT_TRUE(db->Remove(i).ok());
      alive[i] = false;
    }
  const DbStats st = db->stats();
  EXPECT_EQ(st.nodes, kN);
  EXPECT_EQ(st.live + st.tombstones, st.nodes);
  EXPECT_GT(st.tombstone_ratio, 0.2);
  EXPECT_LT(st.tombstone_ratio, 0.4);
  CheckSearches(*db, alive, 60, false);
  CheckSearches(*db, alive, 60, true);
}

TEST_F(DeletesTest, DeleteCheckpointRecoverKeepsDeletions) {
  std::vector<bool> alive(kN, true);
  {
    auto db = OpenOk();
    ASSERT_TRUE(db);
    Fill(*db);
    for (uint32_t i = 0; i < kN; ++i)
      if (Doomed(i)) {
        ASSERT_TRUE(db->Remove(i).ok());
        alive[i] = false;
      }
    ASSERT_TRUE(db->Checkpoint().ok());
    // More deletes after the snapshot are recovered from the WAL.
    for (uint32_t i = 0; i < kN; i += 50)
      if (alive[i]) {
        ASSERT_TRUE(db->Remove(i).ok());
        alive[i] = false;
      }
  }
  auto db = OpenOk();
  ASSERT_TRUE(db);
  uint64_t live = 0;
  for (bool a : alive) live += a;
  EXPECT_EQ(db->stats().live, live);
  EXPECT_EQ(db->Remove(0).code(), Status::Code::kNotFound);
  CheckSearches(*db, alive, 30, false);
  CheckSearches(*db, alive, 30, true);
}

TEST_F(DeletesTest, ReinsertDeletedIdAfterReopen) {
  {
    auto db = OpenOk();
    ASSERT_TRUE(db);
    Fill(*db);
    ASSERT_TRUE(db->Remove(10).ok());
    ASSERT_TRUE(db->Checkpoint().ok());
  }
  auto db = OpenOk();
  ASSERT_TRUE(db);
  EXPECT_EQ(db->Remove(10).code(), Status::Code::kNotFound);
  AttrValue at[] = {{0, 2}};
  const auto v = RandVec(999999);
  ASSERT_TRUE(db->Insert(10, v, at).ok());
  EXPECT_EQ(db->stats().nodes, kN + 1);  // a re-inserted id gets a new NodeId
  auto r = db->Search(v, 1, Eq{0, 2}, Strategy::TraverseStrict);
  ASSERT_FALSE(is_error(r));
  const Hits& h = std::get<Hits>(r);
  ASSERT_EQ(h.size(), 1u);
  EXPECT_EQ(h[0].first, 10u);
  EXPECT_EQ(h[0].second, 0.0f);
}

TEST_F(DeletesTest, DeleteAllReturnsEmpty) {
  auto db = OpenOk();
  ASSERT_TRUE(db);
  for (uint32_t i = 0; i < 200; ++i) {
    AttrValue at[] = {{0, i % 3}};
    ASSERT_TRUE(db->Insert(i, RandVec(i), at).ok());
  }
  for (uint32_t i = 0; i < 200; ++i) ASSERT_TRUE(db->Remove(i).ok());
  EXPECT_EQ(db->stats().tombstone_ratio, 1.0);
  for (Strategy s : kAll)
    for (const FilterExpr& f : {FilterExpr{True{}}, FilterExpr{Eq{0, 1}}}) {
      auto r = db->Search(RandVec(5), 10, f, s);
      ASSERT_FALSE(is_error(r));
      EXPECT_TRUE(std::get<Hits>(r).empty());
    }
  ASSERT_TRUE(db->Checkpoint().ok());
  db.reset();
  db = OpenOk();
  ASSERT_TRUE(db);
  auto r = db->Search(RandVec(5), 10, True{});
  ASSERT_FALSE(is_error(r));
  EXPECT_TRUE(std::get<Hits>(r).empty());
}

}  // namespace
