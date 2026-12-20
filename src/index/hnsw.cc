// STUB (Day 2 interface freeze). Real implementation: Days 3–5.
#include "index/hnsw.h"

namespace vecdb {

int hnsw_level(uint64_t, NodeId, uint32_t) { return 0; }

HnswIndex::HnswIndex(uint32_t dim, HnswParams p, DistFn dist, size_t capacity)
    : dim_(dim), p_(p), dist_(dist), capacity_(capacity) {}
HnswIndex::~HnswIndex() = default;
NodeId HnswIndex::insert(const float*) { return 0; }
const float* HnswIndex::vector(NodeId) const { return nullptr; }
size_t HnswIndex::size() const { return 0; }
std::span<const NodeId> HnswIndex::neighbors(NodeId, int) const { return {}; }
int HnswIndex::level(NodeId) const { return 0; }
NodeId HnswIndex::entry_point() const { return 0; }
int HnswIndex::max_level() const { return 0; }
void HnswIndex::save(SectionWriter&) const {}
Result<std::unique_ptr<HnswIndex>> HnswIndex::load(SectionReader&) {
  return Status::NotImplemented("HnswIndex::load");
}

}  // namespace vecdb
