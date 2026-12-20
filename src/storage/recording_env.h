// Env decorator that logs every call (and file operation) in order, for tests.
#pragma once

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "storage/env.h"

namespace vecdb {

class RecordingEnv final : public Env {
 public:
  explicit RecordingEnv(Env* base) : base_(base) {}

  std::vector<std::string> calls() const {  // a copy, taken under the lock
    std::lock_guard<std::mutex> lock(mu_);
    return calls_;
  }
  void clear() {
    std::lock_guard<std::mutex> lock(mu_);
    calls_.clear();
  }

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

  void Log(std::string entry) {
    std::lock_guard<std::mutex> lock(mu_);
    calls_.push_back(std::move(entry));
  }

 private:
  Env* base_;
  mutable std::mutex mu_;
  std::vector<std::string> calls_;
};

}  // namespace vecdb
