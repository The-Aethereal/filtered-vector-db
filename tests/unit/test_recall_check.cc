#include <gtest/gtest.h>

#include <vector>

#include "eval/recall.h"

using namespace vecdb;

namespace {
const float kGt[3] = {1.f, 2.f, 3.f};
const std::vector<uint8_t> kMask = {1, 1, 1, 0, 1};  // id 3 does not pass
}  // namespace

TEST(RecallCheck, CleanResult) {
  std::vector<Neighbor> r = {{0, 1.f}, {1, 2.f}, {2, 3.f}};
  auto c = eval::check_results(r, kGt, 3, 4, kMask);
  EXPECT_DOUBLE_EQ(c.recall, 1.0);
  EXPECT_EQ(c.invalid_ids, 0u);
  EXPECT_EQ(c.duplicate_ids, 0u);
  EXPECT_EQ(c.short_results, 0u);
}

TEST(RecallCheck, InvalidAndOutOfRangeIds) {
  std::vector<Neighbor> r = {{3, 1.f}, {99, 2.f}, {2, 3.f}};
  auto c = eval::check_results(r, kGt, 3, 4, kMask);
  EXPECT_EQ(c.invalid_ids, 2u);
  EXPECT_DOUBLE_EQ(c.recall, 1.0);  // distance-only recall is unchanged
}

TEST(RecallCheck, Duplicates) {
  std::vector<Neighbor> r = {{0, 1.f}, {0, 1.f}, {1, 2.f}};
  auto c = eval::check_results(r, kGt, 3, 4, kMask);
  EXPECT_EQ(c.duplicate_ids, 1u);
}

TEST(RecallCheck, ShortResults) {
  std::vector<Neighbor> r = {{0, 1.f}};
  EXPECT_EQ(eval::check_results(r, kGt, 3, 4, kMask).short_results, 1u);
  // k larger than |S|: min(k,|S|)=2 results suffice.
  std::vector<Neighbor> r2 = {{0, 1.f}, {1, 2.f}};
  EXPECT_EQ(eval::check_results(r2, kGt, 3, 2, kMask).short_results, 0u);
}

TEST(RecallCheck, EmptyFilterConvention) {
  const std::vector<uint8_t> none(5, 0);
  auto c = eval::check_results({}, kGt, 3, 0, none);
  EXPECT_DOUBLE_EQ(c.recall, 1.0);
  EXPECT_EQ(c.short_results, 0u);
  std::vector<Neighbor> r = {{0, 1.f}};
  EXPECT_EQ(eval::check_results(r, kGt, 3, 0, none).invalid_ids, 1u);
}
