// STUB (Day 2 interface freeze). VecDB v0: Day 7.
#include "vecdb/db.h"

namespace vecdb {

Result<std::unique_ptr<VecDB>> VecDB::Open(const Options&) {
  return Status::NotImplemented("VecDB::Open");
}
Status VecDB::Insert(VecId, std::span<const float>, std::span<const AttrValue>) {
  return Status::NotImplemented("VecDB::Insert");
}
Status VecDB::Remove(VecId) { return Status::NotImplemented("VecDB::Remove"); }
Result<std::vector<std::pair<VecId, float>>> VecDB::Search(std::span<const float>, size_t,
                                                           const FilterExpr&, Strategy,
                                                           SearchStats*) {
  return Status::NotImplemented("VecDB::Search");
}
Status VecDB::Checkpoint() { return Status::NotImplemented("VecDB::Checkpoint"); }
Status VecDB::Compact() { return Status::NotImplemented("VecDB::Compact"); }

}  // namespace vecdb
