// Write-ahead log. Format: docs/ARCHITECTURE.md "WAL on-disk format". FROZEN INTERFACE (Day 2) —
// writer Day 5 (B), reader Day 6 (A).
#pragma once

#include <cstdint>
#include <functional>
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
  // The header version follows from what is given: nothing -> 1; `metric` (the numeric value of
  // vecdb::Metric) -> 2; `metric` and `schema_crc` (see schema_crc()) -> 3, which VecDB writes.
  // schema_crc without metric is an InvalidArgument.
  static Result<std::unique_ptr<WalWriter>> Create(
      Env*, const std::string& path, uint32_t dim, uint64_t first_lsn, SyncPolicy,
      std::optional<uint16_t> metric = std::nullopt,
      std::optional<uint32_t> schema_crc = std::nullopt);
  // more = true: the caller will append again before it acknowledges anything, so an fsync that the
  // policy asks for is left to a later Append or Sync.
  Status Append(const WalRecord&, bool more = false);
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

// Reads one segment. Open() reads the whole file and validates it with the reader rule
// (docs/wal_format.md §5): corruption (or a bad/mismatched header) makes Open fail with
// Status::Corruption naming the offset ("refuse to open"); dim mismatch -> InvalidArgument. After
// a successful Open, state() is Clean or TornTail and Next() yields exactly the good records.
// The segment is held in memory (segments are bounded by checkpoints).
class WalReader {
 public:
  static Result<std::unique_ptr<WalReader>> Open(Env*, const std::string& path, uint32_t dim);
  std::optional<WalRecord> Next();
  TailState state() const;
  uint64_t valid_bytes() const;  // end of the last good record (0: no valid header)

  // Additions (Day 6).
  uint64_t first_lsn() const { return first_lsn_; }  // 0 if the header was empty/torn
  uint64_t last_lsn() const { return last_lsn_; }    // first_lsn - 1 if no records
  uint64_t file_bytes() const { return data_.size(); }
  // Metric recorded in the header; nullopt for a version 1 segment (or an empty/torn header).
  std::optional<uint16_t> metric() const { return metric_; }
  // CRC of the attribute names; nullopt before version 3.
  std::optional<uint32_t> schema_crc() const { return schema_crc_; }

 private:
  WalReader() = default;
  Status Validate(const std::string& path);

  std::vector<std::byte> data_;
  uint32_t dim_ = 0;
  uint64_t first_lsn_ = 0, last_lsn_ = 0, valid_ = 0, pos_ = 0;
  std::optional<uint16_t> metric_;
  std::optional<uint32_t> schema_crc_;
  uint64_t header_bytes_ = 28;  // 32 in version 3
  TailState state_ = TailState::Clean;
};

// Max legal Insert payload for `dim` (docs/wal_format.md §4).
constexpr uint64_t wal_max_record_bytes(uint32_t dim) {
  return 8 + 8 + 4 * uint64_t{dim} + 2 + 6 * uint64_t{kMaxAttrs};
}
// "wal-<first_lsn:020>.log"
std::string wal_segment_name(uint64_t first_lsn);

struct WalReplayResult {
  uint64_t last_lsn = 0;  // last LSN seen in the WAL (after_lsn if none)
  uint64_t applied = 0;   // records passed to apply (lsn > after_lsn)
  TailState newest_tail = TailState::Clean;
  uint64_t truncated_bytes = 0;  // removed from the newest segment's torn tail
  std::string newest_segment;    // file name, empty if none or if it was deleted (no valid header)
};

// Recovery: reads every wal-*.log in `dir` in LSN order and calls apply(record) for each record
// with lsn > after_lsn (the snapshot's last_lsn). LSNs must continue without gaps, from at most
// after_lsn + 1, across segments; a torn tail is allowed only in the newest segment, which is then
// truncated to valid_bytes (or deleted if not even its header is valid) and the dir synced.
// Anything else bad -> Status::Corruption. An error from apply is returned as is.
// If `metric` / `schema_crc` is given, a segment that records a different one -> InvalidArgument
// before any of its records is applied and before anything on disk changes. Older segments that do
// not record it are accepted.
Status ReplayWal(Env*, const std::string& dir, uint32_t dim, uint64_t after_lsn,
                 const std::function<Status(const WalRecord&)>& apply, WalReplayResult* out,
                 std::optional<uint16_t> metric = std::nullopt,
                 std::optional<uint32_t> schema_crc = std::nullopt);

// CRC32C over the attribute names in order, each as u32 length + bytes (little-endian).
uint32_t schema_crc(const Schema& schema);

}  // namespace vecdb
