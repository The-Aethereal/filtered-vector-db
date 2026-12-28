// VecDB facade: open/recover, insert, remove, search, checkpoint, compact.
// FROZEN INTERFACE (Day 2) — v0 Day 7. Write path: writer_mutex -> WAL append -> Sync -> apply ->
// ack.
#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "index/hnsw.h"
#include "meta/filter.h"
#include "storage/wal.h"
#include "vecdb/status.h"
#include "vecdb/strategy.h"

namespace vecdb {

// What a database is created with. The engine stores it in the directory (vecdb.meta) and every
// later Open uses the stored values.
struct Settings {
  uint32_t dim = 0;
  Metric metric = Metric::L2;
  HnswParams hnsw;
  Schema schema;
  // True only for a cosine database made by the 1.0.x command line tool. It holds normalised
  // vectors under the inner-product metric, so Insert and Search normalise their input and
  // distances are -cos, exactly as that tool reported them. Every other cosine database returns
  // 1 - cos.
  bool normalized = false;
};

// Opening an existing database: dim = 0 takes every setting from the directory. With dim given,
// dim, metric and schema must match the stored ones (InvalidArgument otherwise). hnsw is only used
// to create a database: an existing one keeps its stored values (see VecDB::settings()).
struct Options {
  std::string dir;
  uint32_t dim = 0;
  Schema schema;
  HnswParams hnsw;
  Metric metric = Metric::L2;
  SyncPolicy sync = SyncPolicy::EveryRecord;
  Env* env = nullptr;  // nullptr = default PosixEnv

  // Automatic maintenance, done inside the write that makes it due: that write takes as long as the
  // checkpoint or compaction, other writes wait, searches go on. These two are not stored in the
  // database; each Open chooses.
  //
  // Checkpoint once this many writes are in the log since the last snapshot, and at least a quarter
  // as many as there are vectors (so that a large database is not rewritten for every few changes).
  // Bounds the log and the time Open needs to replay it. 0 = never.
  uint64_t checkpoint_every = 10000;
  // Compact instead, once this share of the index is deleted vectors (and at least 1,000 of them).
  // Off (0) by default, because a compaction rebuilds the index: about as long as inserting every
  // live vector again. 0.3 is a good value if you delete or replace a lot.
  double compact_at = 0;
};

// Tombstone accounting: deleted nodes stay in the graph as routing nodes until Compact().
struct DbStats {
  uint64_t nodes = 0;            // every node in the graph, live or tombstone
  uint64_t live = 0;             // nodes that can be returned
  uint64_t tombstones = 0;       // nodes - live
  double tombstone_ratio = 0.0;  // tombstones / nodes (0 when empty)
  uint64_t log_records = 0;      // writes since the last snapshot: what the next Open replays
  // Why the last automatic checkpoint or compaction failed, e.g. a full disk; ok if it did not.
  // The write that triggered it was not affected. It is tried again after checkpoint_every writes.
  Status maintenance;
};

// One vector of a batch. The memory belongs to the caller and must stay valid during the call.
struct InsertItem {
  VecId id = 0;
  std::span<const float> vec;
  std::span<const AttrValue> attrs;
};
#define VECDB_HAS_BATCH 1

class VecDB {
 public:
  static Result<std::unique_ptr<VecDB>> Open(const Options&);  // recovers
  // Settings of the database in `dir` without opening it (no lock, no recovery). NotFound if there
  // is none; InvalidArgument if 1.0.1 or older wrote it and never made a checkpoint.
  static Result<Settings> ReadSettings(const std::string& dir, Env* env = nullptr);
  const Settings& settings() const;  // constant while the database is open
  Status Insert(VecId, std::span<const float>,
                std::span<const AttrValue>);  // AlreadyExists if live
  // Inserts many vectors with one fsync instead of one each.
  //  * Every item is checked first. If one is invalid, already live or twice in the batch, the
  //  error
  //    names it and nothing is inserted.
  //  * OK means what it means for Insert under the same SyncPolicy: with EveryRecord all of them
  //  are
  //    durable; with EveryN up to 31 of the newest writes, with None any, may be lost in a power
  //    cut.
  //  * The batch is not atomic. A crash in the middle leaves the first items of the batch, in
  //  order,
  //    possibly none or all; never one without those before it. Nothing was acknowledged then, so
  //    insert the batch again and skip ids that exist.
  //  * Searches in other threads may see the first part of a batch before the rest.
  Status InsertBatch(std::span<const InsertItem> items);
  Status Remove(VecId);  // NotFound if unknown or deleted
  // ef: how many candidates a graph search keeps. More is slower and finds more of the true
  // nearest vectors; at least k is used. 0 = max(k, kDefaultEf). An exact scan (Pre) ignores it.
  static constexpr size_t kDefaultEf = 100;
  Result<std::vector<std::pair<VecId, float>>> Search(std::span<const float> q, size_t k,
                                                      const FilterExpr&, Strategy = Strategy::Auto,
                                                      SearchStats* = nullptr, size_t ef = 0);
  // The stored vector of a live id, NotFound otherwise (normalised if settings().normalized).
  Result<std::vector<float>> GetVector(VecId) const;
  DbStats stats() const;  // additive: tombstone ratio for the compaction trigger
  // Searches go on during both; writes wait.
  Status Checkpoint();  // snapshot + WAL rotation, so that the next Open is fast
  Status Compact();     // rebuild without tombstones, then the same
  // Syncs the WAL (so a clean close is durable under EveryN/None too) and releases the directory
  // lock. Idempotent; later calls return InvalidArgument. The destructor calls it, ignoring the
  // error: call Close() yourself to learn whether the final sync succeeded.
  Status Close();
  ~VecDB();
  VecDB(const VecDB&) = delete;
  VecDB& operator=(const VecDB&) = delete;
  // v0 (Day 7): one mutex serializes everything (Day 13 splits it); Search honours Strategy (Auto =
  // planner, Day 14). Any WAL Append/Sync error, or a failure applying an already-synced record,
  // poisons the DB: every later call returns that error until reopen. A failed fsync is never
  // retried.

 private:
  struct Impl;
  explicit VecDB(std::unique_ptr<Impl>);
  std::unique_ptr<Impl> impl_;
};

}  // namespace vecdb
