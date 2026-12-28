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

// ---- edge cases ----
TEST(MetadataEdge, EmptyStore) {
  MetadataStore st(Schema{{"a"}});
  Roaring none;
  EXPECT_TRUE(st.eval(True{}, none).isEmpty());
  EXPECT_TRUE(st.eval(Eq{0, 0}, none).isEmpty());
  EXPECT_TRUE(st.eval(mkNot(Eq{0, 0}), none).isEmpty());
  EXPECT_EQ(st.cardinality(Eq{0, 0}, none), 0u);
  EXPECT_EQ(st.cardinality(True{}, none), 0u);
  EXPECT_EQ(st.get(0, 0), 0u);
  Roaring live = mk({0, 1, 2});  // live rows with no metadata at all
  EXPECT_EQ(st.eval(True{}, live), live);
  EXPECT_EQ(st.eval(mkNot(Eq{0, 5}), live), live);
  EXPECT_TRUE(st.eval(Range{0, 0, UINT32_MAX}, live).isEmpty());
}

// Documents current behaviour: an attribute that was never put() reads as 0 via get() but is NOT
// in any inverted bitmap, so Eq{a,0} does not match it (only explicitly stored 0s match).
TEST(MetadataEdge, AbsentIsNotZero) {
  MetadataStore st(Schema{{"a", "b"}});
  AttrValue av[1] = {{0, 7}};
  st.put(5, av);  // rows 0..4 are padding in the column; attr b never set
  AttrValue z[1] = {{0, 0}};
  st.put(2, z);  // explicit 0
  Roaring live = mk({0, 1, 2, 3, 4, 5});
  EXPECT_EQ(st.get(0, 0), 0u);
  EXPECT_EQ(st.get(5, 1), 0u);
  EXPECT_EQ(st.eval(Eq{0, 0}, live), mk({2}));
  EXPECT_TRUE(st.eval(Eq{1, 0}, live).isEmpty());
  EXPECT_EQ(st.eval(Range{0, 0, 0}, live), mk({2}));
  EXPECT_EQ(st.eval(mkNot(Eq{1, 0}), live), live);
  // Overwriting an absent/0 value must not corrupt the bitmaps.
  AttrValue n[1] = {{0, 3}};
  st.put(2, n);
  EXPECT_TRUE(st.eval(Eq{0, 0}, live).isEmpty());
  EXPECT_EQ(st.eval(Eq{0, 3}, live), mk({2}));
  st.put(2, z);  // back to explicit 0
  EXPECT_EQ(st.eval(Eq{0, 0}, live), mk({2}));
  EXPECT_TRUE(st.eval(Eq{0, 3}, live).isEmpty());
}

TEST(MetadataEdge, PutUnknownAttrIgnored) {
  MetadataStore st(Schema{{"a"}});
  AttrValue av[2] = {{9, 1}, {0, 4}};
  st.put(1, av);
  EXPECT_EQ(st.get(1, 0), 4u);
  EXPECT_EQ(st.get(1, 9), 0u);
  Roaring live = mk({1});
  EXPECT_EQ(st.eval(Eq{0, 4}, live), live);
  EXPECT_TRUE(st.eval(Eq{9, 1}, live).isEmpty());
  EXPECT_EQ(st.cardinality(Eq{9, 1}, live), 0u);
}

TEST(MetadataEdge, ExtremeValuesAndBounds) {
  MetadataStore st(Schema{{"a"}});
  const uint32_t vals[4] = {0, 1, UINT32_MAX - 1, UINT32_MAX};
  Roaring live;
  for (uint32_t i = 0; i < 4; ++i) {
    AttrValue av[1] = {{0, vals[i]}};
    st.put(i, av);
    live.add(i);
  }
  EXPECT_EQ(st.eval(Eq{0, UINT32_MAX}, live), mk({3}));
  EXPECT_EQ(st.eval(Range{0, 0, 0}, live), mk({0}));
  EXPECT_EQ(st.eval(Range{0, UINT32_MAX, UINT32_MAX}, live), mk({3}));
  EXPECT_EQ(st.eval(Range{0, 0, UINT32_MAX}, live), live);
  EXPECT_EQ(st.eval(Range{0, 2, UINT32_MAX - 1}, live), mk({2}));
  EXPECT_EQ(st.eval(Range{0, 2, UINT32_MAX}, live), mk({2, 3}));
  EXPECT_TRUE(st.eval(Range{0, 2, UINT32_MAX - 2}, live).isEmpty());
  EXPECT_EQ(st.cardinality(Range{0, 0, UINT32_MAX}, live), 4u);
  EXPECT_EQ(st.cardinality(Range{0, 2, UINT32_MAX}, live), 2u);
}

TEST(MetadataEdge, RangeLoGreaterThanHiIsEmpty) {
  MetadataStore st(Schema{{"a"}});
  Roaring live;
  for (uint32_t i = 0; i < 5; ++i) {
    AttrValue av[1] = {{0, i}};
    st.put(i, av);
    live.add(i);
  }
  EXPECT_TRUE(st.eval(Range{0, 3, 2}, live).isEmpty());
  EXPECT_TRUE(st.eval(Range{0, UINT32_MAX, 0}, live).isEmpty());
  EXPECT_EQ(st.cardinality(Range{0, 3, 2}, live), 0u);
  EXPECT_EQ(st.eval(mkNot(Range{0, 3, 2}), live), live);
}

TEST_F(MetadataSmall, InDuplicatesAndEmpty) {
  EXPECT_EQ(store.eval(In{0, {1, 1, 1, 2, 2}}, live), mk({1, 2, 5, 7, 8}));
  EXPECT_EQ(store.cardinality(In{0, {1, 1, 1, 2, 2}}, live), 5u);
  EXPECT_TRUE(store.eval(In{0, {}}, live).isEmpty());
  EXPECT_EQ(store.cardinality(In{0, {}}, live), 0u);
  EXPECT_EQ(store.eval(mkNot(In{0, {}}), live), live);
}

TEST_F(MetadataSmall, DeeplyNested) {
  // Not(Not(Not(Eq))) == Not(Eq) against live.
  FilterExpr e = Eq{0, 1};
  for (int i = 0; i < 3; ++i) e = mkNot(e);
  EXPECT_EQ(store.eval(e, live), store.eval(mkNot(Eq{0, 1}), live));
  // 200-deep alternating And/Or around a single leaf is the identity.
  FilterExpr d = Eq{0, 0};
  for (int i = 0; i < 200; ++i) d = (i % 2) ? mkOr({d, Eq{0, 0}}) : mkAnd({d, True{}});
  EXPECT_EQ(store.eval(d, live), mk({0, 3, 6, 9}));
  EXPECT_EQ(store.cardinality(d, live), 4u);
  // De Morgan: Not(And(a,b)) == Or(Not a, Not b)
  FilterExpr a = Eq{0, 0}, b = Range{1, 3, 9};
  EXPECT_EQ(store.eval(mkNot(mkAnd({a, b})), live), store.eval(mkOr({mkNot(a), mkNot(b)}), live));
  // Not(Or(x, Not x)) is empty.
  EXPECT_TRUE(store.eval(mkNot(mkOr({a, mkNot(a)})), live).isEmpty());
}

TEST_F(MetadataSmall, NotRelativeToLiveNotUniverse) {
  // Row 4 has attr0 == 1 but is not live: neither Eq nor Not(Eq) may return it.
  EXPECT_FALSE(store.eval(Eq{0, 1}, live).contains(4));
  EXPECT_FALSE(store.eval(mkNot(Eq{0, 1}), live).contains(4));
  EXPECT_FALSE(store.eval(mkNot(Eq{0, 99}), live).contains(4));
  EXPECT_EQ(store.eval(mkNot(Eq{0, 99}), live), live);
  Roaring empty;
  EXPECT_TRUE(store.eval(mkNot(Eq{0, 1}), empty).isEmpty());
}

TEST_F(MetadataSmall, CardinalityMatchesEval) {
  const std::vector<FilterExpr> qs = {
      True{},
      Eq{0, 1},
      Eq{0, 99},
      Eq{7, 0},
      In{0, {0, 2, 2, 50}},
      In{0, {}},
      Range{1, 2, 5},
      Range{1, 5, 2},
      Range{1, 0, UINT32_MAX},
      mkAnd({}),
      mkOr({}),
      mkAnd({Eq{0, 0}}),
      mkAnd({Eq{0, 0}, Range{1, 3, 9}}),
      mkOr({Eq{1, 1}, Eq{1, 2}, Eq{0, 0}}),
      mkNot(Eq{0, 1}),
      mkNot(mkNot(Eq{0, 1})),
      mkNot(mkAnd({Eq{0, 0}, Range{1, 3, 9}})),
      mkAnd({mkNot(Eq{0, 0}), mkOr({Eq{1, 1}, Range{1, 5, 8}})}),
  };
  for (size_t i = 0; i < qs.size(); ++i)
    EXPECT_EQ(store.cardinality(qs[i], live), store.eval(qs[i], live).cardinality())
        << "query " << i;
  Roaring empty;
  for (size_t i = 0; i < qs.size(); ++i) EXPECT_EQ(store.cardinality(qs[i], empty), 0u) << i;
}

TEST_F(MetadataSmall, CardinalityAfterOverwrite) {
  AttrValue av[1] = {{0, 2}};
  store.put(0, av);
  EXPECT_EQ(store.cardinality(Eq{0, 0}, live), 3u);
  EXPECT_EQ(store.cardinality(Eq{0, 2}, live), store.eval(Eq{0, 2}, live).cardinality());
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

// Thousands of values: ranges read the column instead of merging a bitmap per value, and a delete
// touches one bitmap. Rows without the attribute read as 0 there and must not match a range from 0.
TEST(MetadataDifferential, ManyDistinctValues) {
  std::mt19937 rng(7);
  constexpr uint32_t kN = 5000;
  MetadataStore store(Schema{{"many"}});
  std::vector<int64_t> value(kN, -1);  // -1: not set
  Roaring live;
  for (uint32_t i = 0; i < kN; ++i) {
    live.add(i);
    if (i % 11 == 3) continue;
    value[i] = i % 13 == 0 ? 0 : i % 101 == 0 ? UINT32_MAX : rng() % 6000;
    const AttrValue av[] = {{0, static_cast<uint32_t>(value[i])}};
    store.put(i, av);
  }
  const auto check = [&] {
    for (int q = 0; q < 300; ++q) {
      uint32_t lo = rng() % 6000, hi = rng() % 6000;
      if (lo > hi) std::swap(lo, hi);
      if (q % 5 == 0) lo = 0;
      if (q % 7 == 0) hi = UINT32_MAX;
      Roaring want;
      for (uint32_t i = 0; i < kN; ++i)
        if (live.contains(i) && value[i] >= int64_t{lo} && value[i] <= int64_t{hi}) want.add(i);
      ASSERT_EQ(store.eval(Range{0, lo, hi}, live), want) << lo << ".." << hi;
      ASSERT_EQ(store.cardinality(Range{0, lo, hi}, live), want.cardinality());
    }
  };
  check();
  for (uint32_t i = 0; i < kN; i += 3) {
    store.erase(i);
    live.remove(i);
    EXPECT_FALSE(store.has(i, 0));
  }
  store.erase(0);        // twice is fine
  store.erase(kN + 50);  // and so is a node that was never there
  check();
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
