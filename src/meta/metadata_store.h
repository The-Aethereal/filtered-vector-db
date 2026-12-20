// Columns + inverted Roaring bitmaps. FROZEN INTERFACE (Day 2) — implementation Day 3 (B).
#pragma once

#include <memory>
#include <span>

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
  uint32_t get(NodeId, AttrId) const;  // column read, for post-filter
  roaring::Roaring eval(const FilterExpr&, const roaring::Roaring& live) const;  // Not is vs live
  void save(SectionWriter&) const;
  static Result<std::unique_ptr<MetadataStore>> load(SectionReader&);

 private:
  Schema schema_;
};

}  // namespace vecdb
