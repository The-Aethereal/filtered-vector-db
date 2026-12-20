// STUB (Day 2 interface freeze). Real implementation: Day 3 (B).
#include "meta/metadata_store.h"

#include <utility>

namespace vecdb {

MetadataStore::MetadataStore(Schema s) : schema_(std::move(s)) {}
void MetadataStore::put(NodeId, std::span<const AttrValue>) {}
uint32_t MetadataStore::get(NodeId, AttrId) const { return 0; }
roaring::Roaring MetadataStore::eval(const FilterExpr&, const roaring::Roaring&) const {
  return {};
}
void MetadataStore::save(SectionWriter&) const {}
Result<std::unique_ptr<MetadataStore>> MetadataStore::load(SectionReader&) {
  return Status::NotImplemented("MetadataStore::load");
}

}  // namespace vecdb
