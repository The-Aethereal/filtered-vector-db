// Filter AST evaluation (MetadataStore::eval). Day 3 (B).
#include <algorithm>
#include <memory>
#include <type_traits>
#include <variant>
#include <vector>

#include "meta/metadata_store.h"

namespace vecdb {

namespace {
template <class... Ts>
struct Overloaded : Ts... {
  using Ts::operator()...;
};
template <class... Ts>
Overloaded(Ts...) -> Overloaded<Ts...>;
}  // namespace

// Two ways to the same set. Few values in the range: union their bitmaps. Many values (a timestamp,
// a price): one pass over the column, because finding and merging one tiny bitmap costs about as
// much as comparing 256 numbers. An attribute that was never set reads as 0 in the column, so rows
// with value 0 always come from its bitmap.
roaring::Roaring MetadataStore::eval_range(const Range& q) const {
  using roaring::Roaring;
  if (q.a >= inverted_.size() || q.lo > q.hi) return Roaring();
  const auto& m = inverted_[q.a];
  const auto& col = columns_[q.a];
  const size_t max_union = 16 + col.size() / 256;
  std::vector<const Roaring*> ptrs;
  const auto end = m.upper_bound(q.hi);
  auto it = m.lower_bound(q.lo);
  for (; it != end && ptrs.size() < max_union; ++it) ptrs.push_back(&it->second);
  if (it == end) return Roaring::fastunion(ptrs.size(), ptrs.data());

  const uint32_t lo = std::max(q.lo, 1u), width = q.hi - lo;  // here q.hi >= 1: many values
  Roaring r;
  uint32_t ids[4096];  // block by block: a buffer for the whole column costs more than the scan
  for (size_t from = 0; from < col.size(); from += std::size(ids)) {
    const size_t to = std::min(col.size(), from + std::size(ids));
    size_t n = 0;
    for (size_t i = from; i < to; ++i) {  // no branch: the outcome is unpredictable
      ids[n] = static_cast<uint32_t>(i);
      n += col[i] - lo <= width;
    }
    r.addMany(n, ids);
  }
  if (q.lo == 0)
    if (const auto zero = m.find(0); zero != m.end()) r |= zero->second;
  return r;
}

roaring::Roaring MetadataStore::eval(const FilterExpr& e, const roaring::Roaring& live) const {
  return eval_node(e, live);
}

roaring::Roaring MetadataStore::eval_node(const FilterExpr& e, const roaring::Roaring& live) const {
  using roaring::Roaring;
  return std::visit(Overloaded{[&](const True&) { return live; },
                               [&](const Eq& q) {
                                 if (q.a >= inverted_.size()) return Roaring();
                                 auto it = inverted_[q.a].find(q.v);
                                 if (it == inverted_[q.a].end()) return Roaring();
                                 return it->second & live;
                               },
                               [&](const In& q) {
                                 if (q.a >= inverted_.size()) return Roaring();
                                 std::vector<const Roaring*> ptrs;
                                 for (uint32_t v : q.vs) {
                                   auto it = inverted_[q.a].find(v);
                                   if (it != inverted_[q.a].end()) ptrs.push_back(&it->second);
                                 }
                                 Roaring r = Roaring::fastunion(ptrs.size(), ptrs.data());
                                 r &= live;
                                 return r;
                               },
                               [&](const Range& q) {
                                 Roaring r = eval_range(q);
                                 r &= live;
                                 return r;
                               },
                               [&](const std::shared_ptr<const And>& n) {
                                 if (n->kids.empty()) return live;
                                 Roaring r = eval_node(n->kids[0], live);
                                 for (size_t i = 1; i < n->kids.size(); ++i)
                                   r &= eval_node(n->kids[i], live);
                                 return r;
                               },
                               [&](const std::shared_ptr<const Or>& n) {
                                 Roaring r;
                                 for (const FilterExpr& k : n->kids) r |= eval_node(k, live);
                                 return r;
                               },
                               [&](const std::shared_ptr<const Not>& n) {
                                 Roaring r = live;
                                 r -= eval_node(n->kid, live);
                                 return r;
                               }},
                    e);
}

// Each node has exactly one value per attribute, so the per-value bitmaps of one attribute are
// disjoint and cardinalities of distinct values simply add.
uint64_t MetadataStore::cardinality(const FilterExpr& e, const roaring::Roaring& live) const {
  using roaring::Roaring;
  return std::visit(
      Overloaded{[&](const True&) -> uint64_t { return live.cardinality(); },
                 [&](const Eq& q) -> uint64_t {
                   if (q.a >= inverted_.size()) return 0;
                   auto it = inverted_[q.a].find(q.v);
                   return it == inverted_[q.a].end() ? 0 : it->second.and_cardinality(live);
                 },
                 [&](const In& q) -> uint64_t {
                   if (q.a >= inverted_.size()) return 0;
                   std::vector<uint32_t> vs = q.vs;
                   std::sort(vs.begin(), vs.end());
                   vs.erase(std::unique(vs.begin(), vs.end()), vs.end());
                   uint64_t n = 0;
                   for (uint32_t v : vs) {
                     auto it = inverted_[q.a].find(v);
                     if (it != inverted_[q.a].end()) n += it->second.and_cardinality(live);
                   }
                   return n;
                 },
                 [&](const Range& q) -> uint64_t { return eval_range(q).and_cardinality(live); },
                 [&](const std::shared_ptr<const And>& n) -> uint64_t {
                   if (n->kids.empty()) return live.cardinality();
                   if (n->kids.size() == 1) return cardinality(n->kids[0], live);
                   return eval_node(e, live).cardinality();
                 },
                 [&](const std::shared_ptr<const Or>& n) -> uint64_t {
                   if (n->kids.empty()) return 0;
                   if (n->kids.size() == 1) return cardinality(n->kids[0], live);
                   return eval_node(e, live).cardinality();
                 },
                 [&](const std::shared_ptr<const Not>& n) -> uint64_t {
                   // The kid's result is a subset of live, so the difference is exact.
                   return live.cardinality() - cardinality(n->kid, live);
                 }},
      e);
}

}  // namespace vecdb
