// Day 1 smoke test: the toolchain, GoogleTest and CRoaring are wired up.
#include <gtest/gtest.h>

#include <string>

#include "roaring/roaring.hh"
#include "vecdb/version.h"

TEST(Smoke, Version) { EXPECT_EQ(std::string(vecdb::version()), "0.1.0"); }

TEST(Smoke, RoaringLinks) {
  roaring::Roaring a, b;
  for (uint32_t i = 0; i < 100; ++i) a.add(i);
  for (uint32_t i = 50; i < 150; ++i) b.add(i);
  EXPECT_EQ((a & b).cardinality(), 50u);
  EXPECT_EQ((a | b).cardinality(), 150u);
}
