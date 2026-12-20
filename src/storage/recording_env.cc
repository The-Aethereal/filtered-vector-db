#include "storage/recording_env.h"

namespace vecdb {
namespace {

class RecordingWritable final : public WritableFile {
 public:
  RecordingWritable(RecordingEnv* env, std::string path, std::unique_ptr<WritableFile> base)
      : env_(env), path_(std::move(path)), base_(std::move(base)) {}
  Status Append(std::span<const std::byte> data) override {
    env_->Log("Append " + path_ + " " + std::to_string(data.size()));
    return base_->Append(data);
  }
  Status Sync() override {
    env_->Log("Sync " + path_);
    return base_->Sync();
  }
  Status Close() override {
    env_->Log("Close " + path_);
    return base_->Close();
  }

 private:
  RecordingEnv* env_;
  std::string path_;
  std::unique_ptr<WritableFile> base_;
};

class RecordingSequential final : public SequentialFile {
 public:
  RecordingSequential(RecordingEnv* env, std::string path, std::unique_ptr<SequentialFile> base)
      : env_(env), path_(std::move(path)), base_(std::move(base)) {}
  Status Read(std::span<std::byte> dst, size_t* n) override {
    env_->Log("Read " + path_ + " " + std::to_string(dst.size()));
    return base_->Read(dst, n);
  }

 private:
  RecordingEnv* env_;
  std::string path_;
  std::unique_ptr<SequentialFile> base_;
};

}  // namespace

Status RecordingEnv::NewWritableFile(const std::string& path, std::unique_ptr<WritableFile>* out) {
  Log("NewWritableFile " + path);
  std::unique_ptr<WritableFile> f;
  Status s = base_->NewWritableFile(path, &f);
  if (s.ok()) *out = std::make_unique<RecordingWritable>(this, path, std::move(f));
  return s;
}

Status RecordingEnv::NewAppendableFile(const std::string& path,
                                       std::unique_ptr<WritableFile>* out) {
  Log("NewAppendableFile " + path);
  std::unique_ptr<WritableFile> f;
  Status s = base_->NewAppendableFile(path, &f);
  if (s.ok()) *out = std::make_unique<RecordingWritable>(this, path, std::move(f));
  return s;
}

Status RecordingEnv::NewSequentialFile(const std::string& path,
                                       std::unique_ptr<SequentialFile>* out) {
  Log("NewSequentialFile " + path);
  std::unique_ptr<SequentialFile> f;
  Status s = base_->NewSequentialFile(path, &f);
  if (s.ok()) *out = std::make_unique<RecordingSequential>(this, path, std::move(f));
  return s;
}

uint64_t RecordingEnv::FileSize(const std::string& path) {
  Log("FileSize " + path);
  return base_->FileSize(path);
}

Status RecordingEnv::Rename(const std::string& from, const std::string& to) {
  Log("Rename " + from + " " + to);
  return base_->Rename(from, to);
}

Status RecordingEnv::SyncDir(const std::string& dir) {
  Log("SyncDir " + dir);
  return base_->SyncDir(dir);
}

Status RecordingEnv::Truncate(const std::string& path, uint64_t size) {
  Log("Truncate " + path + " " + std::to_string(size));
  return base_->Truncate(path, size);
}

Status RecordingEnv::List(const std::string& dir, std::vector<std::string>* out) {
  Log("List " + dir);
  return base_->List(dir, out);
}

Status RecordingEnv::LockFile(const std::string& path, std::unique_ptr<FileLock>* out) {
  Log("LockFile " + path);
  return base_->LockFile(path, out);
}

Status RecordingEnv::Remove(const std::string& path) {
  Log("Remove " + path);
  return base_->Remove(path);
}

}  // namespace vecdb
