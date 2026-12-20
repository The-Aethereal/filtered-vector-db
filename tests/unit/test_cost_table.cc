// Day 14 A: cost-table interpolation and edge cases (table-agnostic: holds for any fitted table).
#include <gtest/gtest.h>

#include <cmath>

#include "query/cost_table.h"

using vecdb::Strategy;

TEST(CostTable, InterpolatesBetweenGridPoints) {
  // grid is 0.5 apart in log10 s: the midpoint in log space is the mean of the neighbours.
  const double lo = std::pow(10.0, -2.0), hi = std::pow(10.0, -1.5), mid = std::pow(10.0, -1.75);
  for (Strategy st :
       {Strategy::Pre, Strategy::Post, Strategy::TraverseStrict, Strategy::TraversePermissive}) {
    EXPECT_NEAR(vecdb::table_us(st, mid), 0.5 * (vecdb::table_us(st, lo) + vecdb::table_us(st, hi)),
                1e-6);
    EXPECT_NEAR(vecdb::table_recall(st, mid),
                0.5 * (vecdb::table_recall(st, lo) + vecdb::table_recall(st, hi)), 1e-9);
  }
}

TEST(CostTable, ClampsAtEdges) {
  EXPECT_DOUBLE_EQ(vecdb::table_us(Strategy::Post, 1.0), vecdb::table_us(Strategy::Post, 5.0));
  EXPECT_DOUBLE_EQ(vecdb::table_us(Strategy::Post, 1e-9), vecdb::table_us(Strategy::Post, 1e-4));
  EXPECT_DOUBLE_EQ(vecdb::table_us(Strategy::Post, 0.0), vecdb::table_us(Strategy::Post, 1e-4));
  EXPECT_DOUBLE_EQ(vecdb::table_us(Strategy::Auto, 0.1), vecdb::table_us(Strategy::Pre, 0.1));
}

TEST(CostTable, PreIsExactAndMonotoneInSelectivity) {
  double prev = 0;
  for (double ls = -4; ls <= 0; ls += 0.25) {
    const double s = std::pow(10.0, ls);
    EXPECT_DOUBLE_EQ(vecdb::table_recall(Strategy::Pre, s), 1.0);
    const double u = vecdb::table_us(Strategy::Pre, s);
    EXPECT_GE(u, prev);  // pre cost grows with |S|
    prev = u;
  }
}

TEST(CostTable, BestByTableEdgeCases) {
  EXPECT_EQ(vecdb::best_by_table(0.0, 0.9), Strategy::Pre);
  EXPECT_EQ(vecdb::best_by_table(-1.0, 0.9), Strategy::Pre);
  // An unreachable recall target can only be met by exact Pre.
  for (double s : {1e-4, 1e-2, 0.3, 1.0}) EXPECT_EQ(vecdb::best_by_table(s, 1.0), Strategy::Pre);
  // Recall target above anything achievable falls back to Pre rather than failing.
  EXPECT_EQ(vecdb::best_by_table(0.5, 2.0), Strategy::Pre);
}

TEST(CostTable, ChoiceMeetsRecallAndIsCheapestQualifying) {
  for (double ls = -4; ls <= 0; ls += 0.125) {
    const double s = std::pow(10.0, ls);
    const Strategy c = vecdb::best_by_table(s, 0.9);
    EXPECT_GE(vecdb::table_recall(c, s), 0.9);
    for (Strategy st :
         {Strategy::Pre, Strategy::Post, Strategy::TraverseStrict, Strategy::TraversePermissive}) {
      if (vecdb::table_recall(st, s) >= 0.9) {
        EXPECT_LE(vecdb::table_us(c, s), vecdb::table_us(st, s) + 1e-9);
      }
    }
  }
}
