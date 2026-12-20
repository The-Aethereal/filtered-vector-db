// MetadataStore: columns + inverted Roaring bitmaps. Day 3 (B). eval() lives in filter_eval.cc.
#include "meta/metadata_store.h"

#include <utility>

namespace vecdb {

MetadataStore::MetadataStore(Schema s)
    : schema_(std::move(s)), columns_(schema_.attrs.size()), inverted_(schema_.attrs.size()) {}

void MetadataStore::put(NodeId id, std::span<const AttrValue> vals) {
  for (const AttrValue& av : vals) {
    if (av.attr >= columns_.size()) continue;  // unknown attribute: ignore
    auto& col = columns_[av.attr];
    auto& inv = inverted_[av.attr];
    if (col.size() <= id) col.resize(static_cast<size_t>(id) + 1, 0);
    const uint32_t old = col[id];
    if (old != av.value) {
      if (auto it = inv.find(old); it != inv.end()) {
        it->second.remove(id);
        if (it->second.isEmpty()) inv.erase(it);
      }
    }
    col[id] = av.value;
    inv[av.value].add(id);
  }
}

uint32_t MetadataStore::get(NodeId id, AttrId a) const {
  if (a >= columns_.size()) return 0;
  const auto& col = columns_[a];
  return id < col.size() ? col[id] : 0;
}

void MetadataStore::save(SectionWriter&) const {}  // Day 8
Result<std::unique_ptr<MetadataStore>> MetadataStore::load(SectionReader&) {
  return Status::NotImplemented("MetadataStore::load");
}

}  // namespace vecdb
