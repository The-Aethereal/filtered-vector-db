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

// Format constant (docs/wal_format.md §4): max attributes per Insert record.
constexpr uint32_t kMaxAttrs = 16;
// SyncPolicy::EveryN syncs once this many records are unsynced. EveryN acks mean "applied", not
// "durable": up to kWalSyncEveryN - 1 acked records can vanish on power loss (never on kill -9).
constexpr uint32_t kWalSyncEveryN = 32;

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
  uint64_t last_lsn() const;  // first_lsn - 1 before any record
  // True once an Append/Sync failed; every later Append/Sync returns the stored error.
  bool poisoned() const { return !poison_.ok(); }
  ~WalWriter();

 private:
  WalWriter(std::unique_ptr<WritableFile> file, uint32_t dim, uint64_t first_lsn, SyncPolicy policy)
      : file_(std::move(file)), dim_(dim), next_lsn_(first_lsn), policy_(policy) {}
  Status SyncFile();

  std::unique_ptr<WritableFile> file_;
  uint32_t dim_;
  uint64_t next_lsn_;  // lsn the next Append must carry
  SyncPolicy policy_;
  uint32_t unsynced_ = 0;
  Status poison_;  // ok until the first I/O failure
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
