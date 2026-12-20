// STUB (Day 2 interface freeze). Real implementation: WAL Days 5–6, snapshots Day 8.
#include "storage/snapshot.h"
#include "storage/wal.h"

namespace vecdb {

Result<std::unique_ptr<WalReader>> WalReader::Open(Env*, const std::string&, uint32_t) {
  return Status::NotImplemented("WalReader::Open");
}
std::optional<WalRecord> WalReader::Next() { return std::nullopt; }
TailState WalReader::state() const { return TailState::Clean; }
uint64_t WalReader::valid_bytes() const { return 0; }

void SectionWriter::add(uint32_t, std::span<const std::byte>) {}
Status SectionWriter::commit(Env*, const std::string&, uint64_t) {
  return Status::NotImplemented("SectionWriter::commit");
}
Result<SectionReader> SectionReader::open(Env*, const std::string&) {
  return Status::NotImplemented("SectionReader::open");
}
uint64_t SectionReader::size(uint32_t) const { return 0; }
Status SectionReader::read(uint32_t, std::span<std::byte>) {
  return Status::NotImplemented("SectionReader::read");
}

}  // namespace vecdb
