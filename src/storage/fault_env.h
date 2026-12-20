// Env decorator that simulates power loss and injects I/O faults, for durability tests.
// "Append-only model": per file it tracks only the current and the fsynced length; per directory
// it tracks creates, renames and removes whose parent directory has not been SyncDir'ed yet.
// Truncation model: Truncate() and NewWritableFile() on an existing file (O_TRUNC) are NOT durable
// until the file is fsynced. Env::Truncate has no fd, so the rule is: to make a truncate durable,
// reopen the file with NewAppendableFile() and Sync() it. On SimulatePowerLoss the durable bytes
// from before the first unsynced truncate may reappear (see TruncateLoss).
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "storage/env.h"

namespace vecdb {

class FaultInjectionEnv final : public Env {
 public:
  // What a power loss does to a file whose truncate (or O_TRUNC reopen) was not yet synced.
  enum class TruncateLoss {
    kAlwaysRestore,  // the pre-truncate durable bytes always come back
    kRandom,         // per file, deterministic from the seed: restored or truncated
  };

  explicit FaultInjectionEnv(Env* base) : base_(base) {}

  void set_truncate_loss(TruncateLoss m) { truncate_loss_ = m; }

  // Power loss: every tracked file keeps its synced bytes plus (if keep_unsynced_prefix) a random
  // contiguous prefix of its unsynced bytes (length uniform in [0, unsynced], deterministic from
  // seed); then unsynced creates, renames and removes are undone, newest first. Afterwards every
  // file counts as synced at its new length and nothing is pending. Open handles are stale.
  Status SimulatePowerLoss(uint64_t seed, bool keep_unsynced_prefix = true);
  Status DropUnsyncedData() { return SimulatePowerLoss(0, false); }

  // The (n+1)-th Sync / Append call from now (n = 0: the next one) returns IOError; the failing
  // Append writes nothing and the failing Sync does not advance the synced length. Later calls
  // succeed again.
  void FailSyncAfter(int n);
  void FailAppendAfter(int n);
  void ResetFaults();

  uint64_t synced_size(const std::string& path) const;

  Status NewWritableFile(const std::string& path, std::unique_ptr<WritableFile>* out) override;
  Status NewAppendableFile(const std::string& path, std::unique_ptr<WritableFile>* out) override;
  Status NewSequentialFile(const std::string& path, std::unique_ptr<SequentialFile>* out) override;
  uint64_t FileSize(const std::string& path) override;
  Status Rename(const std::string& from, const std::string& to) override;
  Status SyncDir(const std::string& dir) override;
  Status Truncate(const std::string& path, uint64_t size) override;
  Status List(const std::string& dir, std::vector<std::string>* out) override;
  Status Remove(const std::string& path) override;
  Status LockFile(const std::string& path, std::unique_ptr<FileLock>* out) override;

 private:
  friend class FaultWritable;
  struct FileState {
    uint64_t len = 0;
    uint64_t synced = 0;
    bool trunc_pending = false;  // a truncate happened that no Sync has made durable yet
    std::string old_durable;     // durable bytes before the first such truncate
  };
  struct DirOp {
    enum Kind { kCreate, kRename, kRemove } kind;
    std::string path;   // create/remove: the file; rename: `to`
    std::string from;   // rename only
    std::string dir_a;  // parent of path
    std::string dir_b;  // rename: parent of from (may equal dir_a)
    bool a_synced = false;
    bool b_synced = false;
    bool had_old = false;   // rename: `to` existed; remove: always true
    std::string old_bytes;  // durable bytes of the replaced / removed file
  };

  Status Open(const std::string& path, bool truncate, std::unique_ptr<WritableFile>* out);
  Status ReadAll(const std::string& path, std::string* out);
  Status WriteAll(const std::string& path, const std::string& bytes);
  Status DurableBytes(const std::string& path, std::string* out);  // synced prefix if tracked
  bool TakeFault(int* countdown);

  Env* base_;
  TruncateLoss truncate_loss_ = TruncateLoss::kRandom;
  mutable std::mutex mu_;
  std::map<std::string, std::shared_ptr<FileState>> files_;
  std::vector<DirOp> pending_;  // oldest first
  int sync_countdown_ = -1;     // -1: no fault armed
  int append_countdown_ = -1;
};

}  // namespace vecdb
