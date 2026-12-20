// Day 2 interface freeze: every frozen header compiles and links. Each module's real tests replace
// the skipped ones below on its implementation day (the stubs are not tested for behaviour).
#include <gtest/gtest.h>

#include "index/hnsw.h"
#include "meta/metadata_store.h"
#include "storage/snapshot.h"
#include "storage/wal.h"
#include "vecdb/db.h"

using namespace vecdb;

TEST(Interfaces, StatusAndResult) {
  Result<int> ok = 5;
  Result<int> bad = Status::Corruption("bad CRC");
  EXPECT_FALSE(is_error(ok));
  ASSERT_TRUE(is_error(bad));
  EXPECT_EQ(std::get<Status>(bad).ToString(), "Corruption: bad CRC");
}

TEST(Interfaces, FilterExprIsCopyable) {
  FilterExpr e = std::make_shared<const And>(And{{Eq{0, 3}, Range{2, 10, 20}}});
  FilterExpr copy = e;
  EXPECT_EQ(copy.index(), e.index());
}

TEST(Interfaces, StubsReportNotImplemented) {
  EXPECT_TRUE(is_error(VecDB::Open(Options{})));
  EXPECT_TRUE(is_error(WalWriter::Create(nullptr, "x", 4, 1, SyncPolicy::EveryRecord)));
}

TEST(Interfaces, HnswNotYetImplemented) { GTEST_SKIP() << "Day 3 (A): search_layer, levels"; }
TEST(Interfaces, MetadataNotYetImplemented) { GTEST_SKIP() << "Day 3 (B): MetadataStore"; }
TEST(Interfaces, WalNotYetImplemented) { GTEST_SKIP() << "Days 4-6: Env, WAL writer/reader"; }
