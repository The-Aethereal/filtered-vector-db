// File-system abstraction (LevelDB-style): every file op goes through Env so tests can record or
// inject faults. FROZEN INTERFACE (Day 2) — PosixEnv/RecordingEnv Day 4, FaultInjectionEnv Day 6
// (B).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "vecdb/status.h"

namespace vecdb {

class WritableFile {
 public:
  virtual ~WritableFile() = default;
  virtual Status Append(std::span<const std::byte>) = 0;
  virtual Status Sync() = 0;
  virtual Status Close() = 0;
};

class SequentialFile {
 public:
  virtual ~SequentialFile() = default;
  // Loops until dst is full or EOF; *n = bytes read.
  virtual Status Read(std::span<std::byte> dst, size_t* n) = 0;
};

// Holds an exclusive advisory lock on a file until destroyed.
class FileLock {
 public:
  virtual ~FileLock() = default;
};

class Env {
 public:
  virtual ~Env() = default;
  virtual Status NewWritableFile(const std::string&, std::unique_ptr<WritableFile>*) = 0;
  virtual Status NewAppendableFile(const std::string&, std::unique_ptr<WritableFile>*) = 0;
  virtual Status NewSequentialFile(const std::string&, std::unique_ptr<SequentialFile>*) = 0;
  virtual uint64_t FileSize(const std::string&) = 0;
  virtual Status Rename(const std::string& from, const std::string& to) = 0;
  virtual Status SyncDir(const std::string& dir) = 0;
  virtual Status Truncate(const std::string&, uint64_t size) = 0;
  virtual Status List(const std::string& dir, std::vector<std::string>*) = 0;
  virtual Status Remove(const std::string&) = 0;
  // Additive (non-pure so existing Env subclasses keep compiling): creates `path` if needed and
  // takes an exclusive, non-blocking lock released when *out is destroyed. IOError if another
  // holder has it; the default returns NotImplemented (VecDB::Open then runs without a lock).
  virtual Status LockFile(const std::string& path, std::unique_ptr<FileLock>* out) {
    (void)path;
    (void)out;
    return Status::NotImplemented("Env::LockFile");
  }
};

}  // namespace vecdb
