// Filter AST evaluation (MetadataStore::eval). Day 3 (B).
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

}  // namespace vecdb
