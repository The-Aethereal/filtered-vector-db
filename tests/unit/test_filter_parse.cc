// Day 12: filter expression parser.
#include <gtest/gtest.h>

#include <string>

#include "meta/filter_parse.h"

using namespace vecdb;

namespace {

Schema TestSchema() { return Schema{{"sel", "category", "day"}}; }

FilterExpr MustParse(const std::string& s) {
  auto r = ParseFilter(s, TestSchema());
  EXPECT_FALSE(is_error(r)) << s << ": " << (is_error(r) ? std::get<Status>(r).ToString() : "");
  if (is_error(r)) return True{};
  return std::get<FilterExpr>(std::move(r));
}

std::string ErrOf(const std::string& s) {
  auto r = ParseFilter(s, TestSchema());
  EXPECT_TRUE(is_error(r)) << s;
  if (!is_error(r)) return "";
  EXPECT_EQ(std::get<Status>(r).code(), Status::Code::kInvalidArgument);
  return std::get<Status>(r).message();
}

}  // namespace

TEST(FilterParse, EmptyIsTrue) {
  EXPECT_TRUE(std::holds_alternative<True>(MustParse("")));
  EXPECT_TRUE(std::holds_alternative<True>(MustParse("   ")));
}

TEST(FilterParse, Eq) {
  auto e = MustParse("category = 3");
  ASSERT_TRUE(std::holds_alternative<Eq>(e));
  EXPECT_EQ(std::get<Eq>(e).a, 1);
  EXPECT_EQ(std::get<Eq>(e).v, 3u);
  EXPECT_TRUE(std::holds_alternative<Eq>(MustParse("day==7")));
}

TEST(FilterParse, InAndRange) {
  auto in = MustParse("day IN [1, 2,5]");
  ASSERT_TRUE(std::holds_alternative<In>(in));
  EXPECT_EQ(std::get<In>(in).a, 2);
  EXPECT_EQ(std::get<In>(in).vs, (std::vector<uint32_t>{1, 2, 5}));
  auto r1 = MustParse("day IN [3..9]");
  ASSERT_TRUE(std::holds_alternative<Range>(r1));
  EXPECT_EQ(std::get<Range>(r1).lo, 3u);
  EXPECT_EQ(std::get<Range>(r1).hi, 9u);
  auto r2 = MustParse("day between 3 and 9");
  ASSERT_TRUE(std::holds_alternative<Range>(r2));
  EXPECT_EQ(std::get<Range>(r2).hi, 9u);
}

TEST(FilterParse, Comparisons) {
  const auto range = [](const std::string& text) {
    const auto e = MustParse(text);
    EXPECT_TRUE(std::holds_alternative<Range>(e)) << text;
    const Range r = std::holds_alternative<Range>(e) ? std::get<Range>(e) : Range{9, 9, 9};
    EXPECT_EQ(r.a, 2);
    return std::pair{r.lo, r.hi};
  };
  EXPECT_EQ(range("day < 5"), (std::pair{0u, 4u}));
  EXPECT_EQ(range("day<=5"), (std::pair{0u, 5u}));
  EXPECT_EQ(range("day > 5"), (std::pair{6u, UINT32_MAX}));
  EXPECT_EQ(range("day>=5"), (std::pair{5u, UINT32_MAX}));
  EXPECT_EQ(range("day <= 4294967295"), (std::pair{0u, UINT32_MAX}));
  for (const char* nothing : {"day < 0", "day > 4294967295"}) {
    const auto e = MustParse(nothing);
    ASSERT_TRUE(std::holds_alternative<In>(e)) << nothing;
    EXPECT_TRUE(std::get<In>(e).vs.empty());
  }
  const auto e = MustParse("day != 5");
  ASSERT_TRUE(std::holds_alternative<std::shared_ptr<const Not>>(e));
  EXPECT_EQ(std::get<Eq>(std::get<std::shared_ptr<const Not>>(e)->kid).v, 5u);
  EXPECT_TRUE(std::holds_alternative<std::shared_ptr<const And>>(
      MustParse("day >= 1 AND day < 9 AND NOT sel != 2")));
}

TEST(FilterParse, AndOrNotPrecedence) {
  // a OR b AND c  ==  a OR (b AND c)
  auto e = MustParse("sel = 1 OR category = 2 AND day = 3");
  ASSERT_TRUE(std::holds_alternative<std::shared_ptr<const Or>>(e));
  const auto& o = *std::get<std::shared_ptr<const Or>>(e);
  ASSERT_EQ(o.kids.size(), 2u);
  EXPECT_TRUE(std::holds_alternative<Eq>(o.kids[0]));
  EXPECT_TRUE(std::holds_alternative<std::shared_ptr<const And>>(o.kids[1]));
}

TEST(FilterParse, ParensAndNot) {
  auto e = MustParse("NOT (sel = 1 OR category = 2) AND day IN [1,2]");
  ASSERT_TRUE(std::holds_alternative<std::shared_ptr<const And>>(e));
  const auto& a = *std::get<std::shared_ptr<const And>>(e);
  ASSERT_EQ(a.kids.size(), 2u);
  EXPECT_TRUE(std::holds_alternative<std::shared_ptr<const Not>>(a.kids[0]));
  EXPECT_TRUE(std::holds_alternative<In>(a.kids[1]));
}

TEST(FilterParse, ExampleFromCli) {
  auto e = MustParse("category = 3 AND day IN [1,2]");
  ASSERT_TRUE(std::holds_alternative<std::shared_ptr<const And>>(e));
  EXPECT_EQ(std::get<std::shared_ptr<const And>>(e)->kids.size(), 2u);
}

TEST(FilterParse, Errors) {
  EXPECT_NE(ErrOf("nosuch = 1").find("unknown attribute 'nosuch' at column 1"), std::string::npos);
  EXPECT_NE(ErrOf("sel = ").find("at column 7"), std::string::npos);
  EXPECT_NE(ErrOf("sel = x").find("expected a number"), std::string::npos);
  EXPECT_NE(ErrOf("sel = 1 AND").find("column 12"), std::string::npos);
  EXPECT_NE(ErrOf("(sel = 1").find("unclosed '(' at column 1"), std::string::npos);
  EXPECT_NE(ErrOf("sel = 1)").find("column 8"), std::string::npos);
  EXPECT_NE(ErrOf("sel = 1 day = 2").find("column 9"), std::string::npos);
  EXPECT_NE(ErrOf("day IN 1,2").find("expected '['"), std::string::npos);
  EXPECT_NE(ErrOf("day IN [1,2").find("end of input"), std::string::npos);
  EXPECT_NE(ErrOf("day IN [1,]").find("column 11"), std::string::npos);
  EXPECT_NE(ErrOf("day IN []").find("column 9"), std::string::npos);
  EXPECT_NE(ErrOf("day IN [9..3]").find("empty range"), std::string::npos);
  EXPECT_NE(ErrOf("day IN [1,2..4]").find("cannot be mixed"), std::string::npos);
  EXPECT_NE(ErrOf("day BETWEEN 5 AND 2").find("empty range"), std::string::npos);
  EXPECT_NE(ErrOf("sel = 99999999999").find("out of range"), std::string::npos);
  EXPECT_NE(ErrOf("sel").find("expected a comparison, IN or BETWEEN"), std::string::npos);
  EXPECT_NE(ErrOf("sel >").find("expected a number after a comparison"), std::string::npos);
  EXPECT_NE(ErrOf("sel ! 1").find("expected '!='"), std::string::npos);
  EXPECT_NE(ErrOf("sel <> 1").find("got '>'"), std::string::npos);
  EXPECT_NE(ErrOf("AND sel = 1").find("column 1"), std::string::npos);
}

TEST(FilterParse, DeepNestingRejected) {
  std::string s(200, '(');
  s += "sel = 1";
  s += std::string(200, ')');
  EXPECT_NE(ErrOf(s).find("nested too deeply"), std::string::npos);
}
