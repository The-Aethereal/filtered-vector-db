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

namespace vecdb {

enum class Strategy { Pre, Post, TraverseStrict, TraversePermissive, Auto };

struct Options {
  std::string dir;
  uint32_t dim = 0;
  Schema schema;
  HnswParams hnsw;
  Metric metric = Metric::L2;
  SyncPolicy sync = SyncPolicy::EveryRecord;
  Env* env = nullptr;  // nullptr = default PosixEnv
};

// Tombstone accounting: deleted nodes stay in the graph as routing nodes until Compact().
struct DbStats {
  uint64_t nodes = 0;            // every node in the graph, live or tombstone
  uint64_t live = 0;             // nodes that can be returned
  uint64_t tombstones = 0;       // nodes - live
  double tombstone_ratio = 0.0;  // tombstones / nodes (0 when empty)
};

class VecDB {
 public:
  static Result<std::unique_ptr<VecDB>> Open(const Options&);  // recovers
  Status Insert(VecId, std::span<const float>,
                std::span<const AttrValue>);  // AlreadyExists if live
  Status Remove(VecId);                       // NotFound if unknown or deleted
  Result<std::vector<std::pair<VecId, float>>> Search(std::span<const float> q, size_t k,
                                                      const FilterExpr&, Strategy = Strategy::Auto,
                                                      SearchStats* = nullptr);
  DbStats stats() const;  // additive: tombstone ratio for the compaction trigger
  Status Checkpoint();  // snapshot + WAL rotation
  Status Compact();     // rebuild without tombstones
  // Syncs the WAL (so a clean close is durable under EveryN/None too) and releases the directory
  // lock. Idempotent; later calls return InvalidArgument. The destructor calls it, ignoring the
  // error: call Close() yourself to learn whether the final sync succeeded.
  Status Close();
  ~VecDB();
  VecDB(const VecDB&) = delete;
  VecDB& operator=(const VecDB&) = delete;
  // v0 (Day 7): one mutex serializes everything (Day 13 splits it); Search honours Strategy (Auto = planner, Day 14).
  // Any WAL Append/Sync error, or a failure applying an already-synced record, poisons the DB:
  // every later call returns that error until reopen. A failed fsync is never retried.

 private:
  struct Impl;
  explicit VecDB(std::unique_ptr<Impl>);
  std::unique_ptr<Impl> impl_;
};

}  // namespace vecdb
