// Columns + inverted Roaring bitmaps. FROZEN INTERFACE (Day 2) — implementation Day 3 (B).
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <vector>

#include "core/types.h"
#include "meta/filter.h"
#include "meta/schema.h"
#include "roaring/roaring.hh"
#include "vecdb/status.h"

namespace vecdb {

class SectionWriter;
class SectionReader;

class MetadataStore {
 public:
  explicit MetadataStore(Schema);
  void put(NodeId, std::span<const AttrValue>);
  // Drops the node from every inverted bitmap (a deleted node stays in the columns, which are
  // positional). Idempotent; emptied value entries are erased so save() stays deterministic.
  void erase(NodeId);
  uint32_t get(NodeId, AttrId) const;  // column read, for post-filter; 0 if never set
  bool has(NodeId, AttrId) const;      // true if put() set it (and the node was not erased)
  const Schema& schema() const { return schema_; }
  roaring::Roaring eval(const FilterExpr&, const roaring::Roaring& live) const;  // Not is vs live
  // |eval(e, live)| without materialising when cheap (Eq/In/Range/True/Not are exact, no bitmap
  // built; And/Or fall back to eval). Additive selectivity-estimate API.
  uint64_t cardinality(const FilterExpr&, const roaring::Roaring& live) const;
  void save(SectionWriter&) const;
  static Result<std::unique_ptr<MetadataStore>> load(SectionReader&);

 private:
  roaring::Roaring eval_node(const FilterExpr&, const roaring::Roaring& live) const;
  roaring::Roaring eval_range(const Range&) const;  // not yet restricted to live

  Schema schema_;
  std::vector<std::vector<uint32_t>> columns_;                  // [attr][NodeId]
  std::vector<std::map<uint32_t, roaring::Roaring>> inverted_;  // [attr][value] -> ids
};

}  // namespace vecdb
