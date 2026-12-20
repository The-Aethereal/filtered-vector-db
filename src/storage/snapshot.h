// Snapshot = numbered, checksummed sections. Knows nothing about graphs or bitmaps.
// Format: docs/ARCHITECTURE.md "Snapshot on-disk format". FROZEN INTERFACE (Day 2) — Day 8 (B).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "storage/env.h"
#include "vecdb/status.h"

namespace vecdb {

class SectionWriter {
 public:
  // Copies the bytes (the caller's buffer may be freed or reused right after). Adding the same id
  // twice makes commit() fail with InvalidArgument.
  void add(uint32_t id, std::span<const std::byte>);
  // snap.tmp -> fsync -> rename to snap-<last_lsn>.bin -> fsync(dir)
  Status commit(Env*, const std::string& dir, uint64_t last_lsn);

 private:
  struct Entry {
    uint32_t id;
    std::vector<std::byte> bytes;
  };
  std::vector<Entry> sections_;
};

class SectionReader {
 public:
  static Result<SectionReader> open(Env*, const std::string& path);  // verifies CRCs
  uint64_t size(uint32_t id) const;  // 0 for an unknown id (use has() to tell apart)
  // Fills dst (dst.size() must equal size(id)) straight from the file and verifies the section
  // CRC: Corruption on mismatch or truncation, NotFound for an unknown id. The file is read
  // sequentially: reading sections in ascending id order costs one pass; going backwards reopens.
  Status read(uint32_t id, std::span<std::byte> dst);  // straight into aligned memory
  bool has(uint32_t id) const;
  uint64_t last_lsn() const { return last_lsn_; }

 private:
  struct Entry {
    uint32_t id;
    uint32_t crc;
    uint64_t offset, size;
  };
  SectionReader() = default;
  Env* env_ = nullptr;
  std::string path_;
  uint64_t last_lsn_ = 0;
  std::vector<Entry> entries_;
  std::unique_ptr<SequentialFile> file_;  // open file, positioned at pos_
  uint64_t pos_ = 0;
};

}  // namespace vecdb
