// Write-ahead log. Format: docs/ARCHITECTURE.md "WAL on-disk format". FROZEN INTERFACE (Day 2) —
// writer Day 5 (B), reader Day 6 (A).
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/types.h"
#include "meta/schema.h"
#include "storage/env.h"
#include "vecdb/status.h"

namespace vecdb {

enum class SyncPolicy { EveryRecord, EveryN, None };
enum class RecType : uint8_t { Insert = 1, Delete = 2 };  // checkpoints rotate segments; no record

struct WalRecord {
  RecType type;
  uint64_t lsn;
  VecId id;
  std::vector<float> vec;        // Insert only
  std::vector<AttrValue> attrs;  // Insert only
};

class WalWriter {
 public:
  // Creates a new segment: header written + Synced, then SyncDir, before any record is acked.
  static Result<std::unique_ptr<WalWriter>> Create(Env*, const std::string& path, uint32_t dim,
                                                   uint64_t first_lsn, SyncPolicy);
  Status Append(const WalRecord&);
  Status Sync();
  uint64_t last_lsn() const;
};

enum class TailState { Clean, TornTail, Corruption };

class WalReader {
 public:
  static Result<std::unique_ptr<WalReader>> Open(Env*, const std::string& path, uint32_t dim);
  std::optional<WalRecord> Next();
  TailState state() const;
  uint64_t valid_bytes() const;
};

}  // namespace vecdb
