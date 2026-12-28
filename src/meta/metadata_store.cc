// MetadataStore: columns + inverted Roaring bitmaps. Day 3 (B). eval() lives in filter_eval.cc.
#include "meta/metadata_store.h"

#include <cstring>
#include <utility>

#include "core/bytes.h"
#include "meta/roaring_util.h"
#include "storage/section_ids.h"
#include "storage/snapshot.h"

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

void MetadataStore::erase(NodeId id) {
  // A node is only ever in the bitmap of its column value (put() keeps it that way, load() checks
  // it), so one lookup per attribute is enough, however many values there are.
  for (size_t a = 0; a < inverted_.size(); ++a) {
    if (id >= columns_[a].size()) continue;
    const auto it = inverted_[a].find(columns_[a][id]);
    if (it == inverted_[a].end()) continue;
    it->second.remove(id);
    if (it->second.isEmpty()) inverted_[a].erase(it);
  }
}

uint32_t MetadataStore::get(NodeId id, AttrId a) const {
  if (a >= columns_.size()) return 0;
  const auto& col = columns_[a];
  return id < col.size() ? col[id] : 0;
}

bool MetadataStore::has(NodeId id, AttrId a) const {
  if (a >= columns_.size() || id >= columns_[a].size()) return false;
  const auto it = inverted_[a].find(columns_[a][id]);
  return it != inverted_[a].end() && it->second.contains(id);
}

// Snapshot (docs/snapshot_format.md). std::map iterates by value, so the output is deterministic.
void MetadataStore::save(SectionWriter& w) const {
  ByteWriter sc;
  sc.u32(static_cast<uint32_t>(schema_.attrs.size()));
  for (const auto& name : schema_.attrs) sc.str(name);
  w.add(kSecMetaSchema, sc.view());

  ByteWriter cols;
  for (const auto& col : columns_) {
    cols.u64(col.size());
    cols.bytes(std::as_bytes(std::span<const uint32_t>(col)));
  }
  w.add(kSecMetaColumns, cols.view());

  ByteWriter inv;
  for (const auto& m : inverted_) {
    inv.u32(static_cast<uint32_t>(m.size()));
    for (const auto& [value, bm] : m) {
      inv.u32(value);
      inv.u32(static_cast<uint32_t>(bm.getSizeInBytes()));
      auto& b = inv.buffer();
      const size_t at = b.size();
      b.resize(at + bm.getSizeInBytes());
      bm.write(reinterpret_cast<char*>(b.data() + at));
    }
  }
  w.add(kSecMetaInverted, inv.view());
}

Result<std::unique_ptr<MetadataStore>> MetadataStore::load(SectionReader& r) {
  const auto bad = [](const std::string& m) {
    return Status::Corruption("metadata snapshot: " + m);
  };
  for (uint32_t id : {kSecMetaSchema, kSecMetaColumns, kSecMetaInverted})
    if (!r.has(id))
      return Status::NotFound("metadata snapshot: missing section " + std::to_string(id));
  std::vector<std::byte> sb(r.size(kSecMetaSchema)), cb(r.size(kSecMetaColumns)),
      ib(r.size(kSecMetaInverted));
  for (auto [id, buf] : {std::pair{kSecMetaSchema, &sb}, std::pair{kSecMetaColumns, &cb},
                         std::pair{kSecMetaInverted, &ib}}) {
    Status s = r.read(id, *buf);
    if (!s.ok()) return s;
  }

  ByteReader sr(sb);
  Schema schema;
  const uint32_t nattr = sr.u32();
  if (nattr > UINT16_MAX) return bad("too many attributes");
  for (uint32_t a = 0; a < nattr && sr.ok(); ++a) schema.attrs.push_back(sr.str());
  if (!sr.done()) return bad("bad schema section");
  auto store = std::make_unique<MetadataStore>(std::move(schema));

  ByteReader cr(cb);
  for (auto& col : store->columns_) {
    const uint64_t len = cr.u64();
    if (len > UINT32_MAX) return bad("bad column length");
    auto raw = cr.bytes(static_cast<size_t>(len) * 4);
    if (!cr.ok()) return bad("bad column section");
    col.resize(static_cast<size_t>(len));
    if (len > 0) std::memcpy(col.data(), raw.data(), raw.size());
  }
  if (!cr.done()) return bad("trailing bytes in column section");

  ByteReader ir(ib);
  for (size_t a = 0; a < store->inverted_.size(); ++a) {
    auto& m = store->inverted_[a];
    const auto& col = store->columns_[a];
    const uint32_t nvals = ir.u32();
    for (uint32_t i = 0; i < nvals && ir.ok(); ++i) {
      const uint32_t value = ir.u32(), nbytes = ir.u32();
      auto raw = ir.bytes(nbytes);
      if (!ir.ok()) return bad("bad inverted section");
      const char* p = reinterpret_cast<const char*>(raw.data());
      if (raw.size() != nbytes) return bad("bad bitmap");
      auto maybe = read_bitmap_untrusted(p, raw.size());
      if (!maybe) return bad("bad bitmap");
      roaring::Roaring bm = std::move(*maybe);
      // Same invariants put() keeps: no empty bitmaps, every id is a row of the column holding
      // exactly this value, values strictly ascending (no duplicates).
      if (bm.isEmpty() || bm.maximum() >= col.size()) return bad("bitmap ids outside column");
      for (uint32_t id : bm)
        if (col[id] != value) return bad("bitmap disagrees with column");
      if (!m.emplace(value, std::move(bm)).second) return bad("duplicate inverted value");
    }
  }
  if (!ir.done()) return bad("bad inverted section");
  return store;
}

}  // namespace vecdb
