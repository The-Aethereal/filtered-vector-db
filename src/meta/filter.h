// Filter AST. FROZEN INTERFACE (Day 2) — evaluation Day 3.
#pragma once

#include <cstdint>
#include <memory>
#include <variant>
#include <vector>

#include "meta/schema.h"

namespace vecdb {

struct Eq {
  AttrId a;
  uint32_t v;
};
struct In {
  AttrId a;
  std::vector<uint32_t> vs;
};
struct Range {
  AttrId a;
  uint32_t lo, hi;
};  // inclusive; used for time buckets
struct And;
struct Or;
struct Not;
struct True {};  // no filter

// Copyable: a tiny immutable AST built once per query.
using FilterExpr = std::variant<True, Eq, In, Range, std::shared_ptr<const And>,
                                std::shared_ptr<const Or>, std::shared_ptr<const Not>>;

struct And {
  std::vector<FilterExpr> kids;
};
struct Or {
  std::vector<FilterExpr> kids;
};
struct Not {
  FilterExpr kid;
};

}  // namespace vecdb
