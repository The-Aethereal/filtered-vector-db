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
                                 if (q.a >= inverted_.size() || q.lo > q.hi) return Roaring();
                                 const auto& m = inverted_[q.a];
                                 std::vector<const Roaring*> ptrs;
                                 auto end = m.upper_bound(q.hi);
                                 for (auto it = m.lower_bound(q.lo); it != end; ++it)
                                   ptrs.push_back(&it->second);
                                 Roaring r = Roaring::fastunion(ptrs.size(), ptrs.data());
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
                 [&](const Range& q) -> uint64_t {
                   if (q.a >= inverted_.size() || q.lo > q.hi) return 0;
                   const auto& m = inverted_[q.a];
                   uint64_t n = 0;
                   auto end = m.upper_bound(q.hi);
                   for (auto it = m.lower_bound(q.lo); it != end; ++it)
                     n += it->second.and_cardinality(live);
                   return n;
                 },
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
