// Snapshot = numbered, checksummed sections. Knows nothing about graphs or bitmaps.
// Format: docs/ARCHITECTURE.md "Snapshot on-disk format". FROZEN INTERFACE (Day 2) — Day 8 (B).
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include "storage/env.h"
#include "vecdb/status.h"

namespace vecdb {

class SectionWriter {
 public:
  void add(uint32_t id, std::span<const std::byte>);
  // snap.tmp -> fsync -> rename to snap-<last_lsn>.bin -> fsync(dir)
  Status commit(Env*, const std::string& dir, uint64_t last_lsn);
};

class SectionReader {
 public:
  static Result<SectionReader> open(Env*, const std::string& path);  // verifies CRCs
  uint64_t size(uint32_t id) const;
  Status read(uint32_t id, std::span<std::byte> dst);  // straight into aligned memory
};

}  // namespace vecdb
