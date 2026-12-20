#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <random>
#include <vector>

#include "meta/metadata_store.h"

using namespace vecdb;
using roaring::Roaring;

namespace {

FilterExpr mkAnd(std::vector<FilterExpr> k) {
  return std::make_shared<const And>(And{std::move(k)});
}
FilterExpr mkOr(std::vector<FilterExpr> k) { return std::make_shared<const Or>(Or{std::move(k)}); }
FilterExpr mkNot(FilterExpr k) { return std::make_shared<const Not>(Not{std::move(k)}); }

Roaring mk(std::initializer_list<uint32_t> ids) { return Roaring::bitmapOfList(ids); }

// 10 rows, attr0 = id % 3, attr1 = id (0..9)
struct MetadataSmall : ::testing::Test {
  MetadataSmall() : store(Schema{{"a", "b"}}) {
    for (uint32_t i = 0; i < 10; ++i) {
      AttrValue av[2] = {{0, i % 3}, {1, i}};
      store.put(i, av);
    }
    for (uint32_t i = 0; i < 10; ++i) live.add(i);
    live.remove(4);  // node 4 is not live
  }
  MetadataStore store;
  Roaring live;
};

TEST_F(MetadataSmall, GetAndMissing) {
  EXPECT_EQ(store.get(7, 1), 7u);
  EXPECT_EQ(store.get(100, 1), 0u);
  EXPECT_EQ(store.get(7, 9), 0u);
}

TEST_F(MetadataSmall, TrueIsLive) { EXPECT_EQ(store.eval(True{}, live), live); }

TEST_F(MetadataSmall, EqRespectsLive) {
  EXPECT_EQ(store.eval(Eq{0, 1}, live), mk({1, 7}));  // 4 is not live
  EXPECT_EQ(store.eval(Eq{0, 0}, live), mk({0, 3, 6, 9}));
}

TEST_F(MetadataSmall, UnknownValueOrAttrIsEmpty) {
  EXPECT_TRUE(store.eval(Eq{0, 99}, live).isEmpty());
  EXPECT_TRUE(store.eval(Eq{7, 0}, live).isEmpty());
  EXPECT_TRUE(store.eval(In{7, {0}}, live).isEmpty());
  EXPECT_TRUE(store.eval(Range{7, 0, 5}, live).isEmpty());
  EXPECT_TRUE(store.eval(In{0, {50, 60}}, live).isEmpty());
}

TEST_F(MetadataSmall, In) { EXPECT_EQ(store.eval(In{0, {1, 2, 77}}, live), mk({1, 2, 5, 7, 8})); }

TEST_F(MetadataSmall, RangeInclusive) {
  EXPECT_EQ(store.eval(Range{1, 2, 5}, live), mk({2, 3, 5}));  // 4 not live
  EXPECT_EQ(store.eval(Range{1, 9, 100}, live), mk({9}));
  EXPECT_TRUE(store.eval(Range{1, 5, 2}, live).isEmpty());
}

TEST_F(MetadataSmall, AndOr) {
  EXPECT_EQ(store.eval(mkAnd({Eq{0, 0}, Range{1, 3, 9}}), live), mk({3, 6, 9}));
  EXPECT_EQ(store.eval(mkOr({Eq{1, 1}, Eq{1, 2}}), live), mk({1, 2}));
}

TEST_F(MetadataSmall, EmptyKids) {
  EXPECT_EQ(store.eval(mkAnd({}), live), live);
  EXPECT_TRUE(store.eval(mkOr({}), live).isEmpty());
}

TEST_F(MetadataSmall, NotIsAgainstLive) {
  Roaring r = store.eval(mkNot(Eq{0, 1}), live);
  EXPECT_EQ(r, mk({0, 2, 3, 5, 6, 8, 9}));
  EXPECT_FALSE(r.contains(4));
  EXPECT_EQ(store.eval(mkNot(True{}), live).cardinality(), 0u);
}

TEST_F(MetadataSmall, PutOverwriteMovesBitmap) {
  AttrValue av[1] = {{0, 2}};
  store.put(0, av);  // was 0
  EXPECT_EQ(store.get(0, 0), 2u);
  EXPECT_EQ(store.eval(Eq{0, 0}, live), mk({3, 6, 9}));
  EXPECT_TRUE(store.eval(Eq{0, 2}, live).contains(0));
}

// ---- differential test ----
#ifdef NDEBUG
constexpr uint32_t kRows = 1000000;
#else
// Debug builds: full 1M rows took ~20 s (naive scan dominates), so use 200k rows here.
constexpr uint32_t kRows = 200000;
#endif
constexpr uint32_t kMax[4] = {1000, 100, 365, 1000};  // exclusive upper bounds

struct Naive {
  std::vector<uint32_t> col[4];
};

FilterExpr randExpr(std::mt19937& g, int depth) {
  auto rnd = [&](uint32_t n) { return static_cast<uint32_t>(g() % n); };
  int kind = depth <= 0 ? static_cast<int>(rnd(3)) : static_cast<int>(rnd(6));
  AttrId a = static_cast<AttrId>(rnd(4));
  switch (kind) {
    case 0:
      return Eq{a, rnd(kMax[a])};
    case 1: {
      In in{a, {}};
      for (uint32_t i = 0, n = 1 + rnd(8); i < n; ++i) in.vs.push_back(rnd(kMax[a]));
      return in;
    }
    case 2: {
      uint32_t x = rnd(kMax[a]), y = rnd(kMax[a]);
      uint32_t w = rnd(4) == 0 ? kMax[a] : 1 + rnd(20);  // mostly narrow, sometimes wide
      uint32_t lo = x < y ? x : y;
      uint32_t hi = lo + w;
      return Range{a, lo, hi};
    }
    case 3:
    case 4: {
      std::vector<FilterExpr> k;
      for (uint32_t i = 0, n = rnd(4); i < n; ++i) k.push_back(randExpr(g, depth - 1));
      return kind == 3 ? mkAnd(std::move(k)) : mkOr(std::move(k));
    }
    default:
      return mkNot(randExpr(g, depth - 1));
  }
}

bool naiveEval(const FilterExpr& e, const Naive& nv, uint32_t row, bool live) {
  struct V {
    const Naive& nv;
    uint32_t row;
    bool live;
    bool operator()(const True&) const { return live; }
    bool operator()(const Eq& q) const { return live && nv.col[q.a][row] == q.v; }
    bool operator()(const In& q) const {
      if (!live) return false;
      for (uint32_t v : q.vs)
        if (nv.col[q.a][row] == v) return true;
      return false;
    }
    bool operator()(const Range& q) const {
      return live && nv.col[q.a][row] >= q.lo && nv.col[q.a][row] <= q.hi;
    }
    bool operator()(const std::shared_ptr<const And>& n) const {
      if (!live) return false;
      for (const auto& k : n->kids)
        if (!naiveEval(k, nv, row, live)) return false;
      return true;
    }
    bool operator()(const std::shared_ptr<const Or>& n) const {
      for (const auto& k : n->kids)
        if (naiveEval(k, nv, row, live)) return true;
      return false;
    }
    bool operator()(const std::shared_ptr<const Not>& n) const {
      return live && !naiveEval(n->kid, nv, row, live);
    }
  };
  return std::visit(V{nv, row, live}, e);
}

TEST(MetadataDifferential, RandomPredicatesMatchNaiveScan) {
  std::mt19937 g(12345);
  MetadataStore store(Schema{{"sel", "category", "day", "cluster"}});
  Naive nv;
  for (auto& c : nv.col) c.resize(kRows);
  Roaring live;
  std::vector<char> is_live(kRows, 0);
  for (uint32_t i = 0; i < kRows; ++i) {
    AttrValue av[4];
    for (int a = 0; a < 4; ++a) {
      nv.col[a][i] = g() % kMax[a];
      av[a] = {static_cast<AttrId>(a), nv.col[a][i]};
    }
    store.put(i, av);
    if (g() % 100 != 0) {
      live.add(i);
      is_live[i] = 1;
    }
  }
  for (int q = 0; q < 200; ++q) {
    FilterExpr e = randExpr(g, 3);
    Roaring got = store.eval(e, live);
    Roaring want;
    for (uint32_t i = 0; i < kRows; ++i)
      if (naiveEval(e, nv, i, is_live[i] != 0)) want.add(i);
    ASSERT_EQ(got.cardinality(), want.cardinality()) << "query " << q;
    ASSERT_TRUE(got == want) << "query " << q;
  }
}

}  // namespace
