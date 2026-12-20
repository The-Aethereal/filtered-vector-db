#include "storage/fault_env.h"

#include <algorithm>
#include <filesystem>

#include "core/rng.h"

namespace vecdb {
namespace {

std::string ParentDir(const std::string& path) {
  size_t pos = path.rfind('/');
  if (pos == std::string::npos) return ".";
  return pos == 0 ? "/" : path.substr(0, pos);
}

bool Exists(const std::string& path) {
  std::error_code ec;
  return std::filesystem::exists(path, ec);
}

}  // namespace

class FaultWritable final : public WritableFile {
 public:
  FaultWritable(FaultInjectionEnv* env, std::shared_ptr<FaultInjectionEnv::FileState> st,
                std::unique_ptr<WritableFile> base)
      : env_(env), st_(std::move(st)), base_(std::move(base)) {}
  Status Append(std::span<const std::byte> data) override {
    std::lock_guard<std::mutex> lock(env_->mu_);
    if (env_->TakeFault(&env_->append_countdown_)) return Status::IOError("injected append fault");
    Status s = base_->Append(data);
    if (s.ok()) st_->len += data.size();
    return s;
  }
  Status Sync() override {
    std::lock_guard<std::mutex> lock(env_->mu_);
    if (env_->TakeFault(&env_->sync_countdown_)) return Status::IOError("injected sync fault");
    Status s = base_->Sync();
    if (s.ok()) {
      st_->synced = st_->len;
      st_->trunc_pending = false;
      st_->old_durable.clear();
    }
    return s;
  }
  Status Close() override { return base_->Close(); }

 private:
  FaultInjectionEnv* env_;
  std::shared_ptr<FaultInjectionEnv::FileState> st_;
  std::unique_ptr<WritableFile> base_;
};

bool FaultInjectionEnv::TakeFault(int* countdown) {
  if (*countdown < 0) return false;
  if (*countdown == 0) {
    *countdown = -1;
    return true;
  }
  --*countdown;
  return false;
}

void FaultInjectionEnv::FailSyncAfter(int n) {
  std::lock_guard<std::mutex> lock(mu_);
  sync_countdown_ = n;
}
void FaultInjectionEnv::FailAppendAfter(int n) {
  std::lock_guard<std::mutex> lock(mu_);
  append_countdown_ = n;
}
void FaultInjectionEnv::ResetFaults() {
  std::lock_guard<std::mutex> lock(mu_);
  sync_countdown_ = append_countdown_ = -1;
}

uint64_t FaultInjectionEnv::synced_size(const std::string& path) const {
  std::lock_guard<std::mutex> lock(mu_);
  auto it = files_.find(path);
  return it == files_.end() ? 0 : it->second->synced;
}

Status FaultInjectionEnv::ReadAll(const std::string& path, std::string* out) {
  std::unique_ptr<SequentialFile> f;
  Status s = base_->NewSequentialFile(path, &f);
  if (!s.ok()) return s;
  out->clear();
  std::string buf(1 << 16, '\0');
  for (;;) {
    size_t n = 0;
    s = f->Read({reinterpret_cast<std::byte*>(buf.data()), buf.size()}, &n);
    if (!s.ok()) return s;
    out->append(buf.data(), n);
    if (n < buf.size()) return Status::OK();
  }
}

Status FaultInjectionEnv::WriteAll(const std::string& path, const std::string& bytes) {
  std::unique_ptr<WritableFile> f;
  Status s = base_->NewWritableFile(path, &f);
  if (!s.ok()) return s;
  s = f->Append({reinterpret_cast<const std::byte*>(bytes.data()), bytes.size()});
  if (s.ok()) s = f->Sync();
  Status c = f->Close();
  return s.ok() ? c : s;
}

Status FaultInjectionEnv::DurableBytes(const std::string& path, std::string* out) {
  auto it = files_.find(path);
  if (it != files_.end() && it->second->trunc_pending) {  // conservative: the pre-truncate bytes
    *out = it->second->old_durable;
    return Status::OK();
  }
  Status s = ReadAll(path, out);
  if (!s.ok()) return s;
  if (it != files_.end()) out->resize(std::min<uint64_t>(out->size(), it->second->synced));
  return Status::OK();
}

Status FaultInjectionEnv::Open(const std::string& path, bool truncate,
                               std::unique_ptr<WritableFile>* out) {
  std::lock_guard<std::mutex> lock(mu_);
  const bool existed = Exists(path);
  std::string old_durable;
  bool trunc_pending = false;
  if (existed) {
    auto prev = files_.find(path);
    if (prev != files_.end() && prev->second->trunc_pending) {
      trunc_pending = true;
      old_durable = prev->second->old_durable;
    } else if (truncate && base_->FileSize(path) > 0) {
      Status d = DurableBytes(path, &old_durable);
      if (!d.ok()) return d;
      trunc_pending = true;  // O_TRUNC is not durable before a Sync
    }
  }
  std::unique_ptr<WritableFile> f;
  Status s = truncate ? base_->NewWritableFile(path, &f) : base_->NewAppendableFile(path, &f);
  if (!s.ok()) return s;
  auto st = std::make_shared<FileState>();
  if (!truncate) st->len = st->synced = base_->FileSize(path);
  st->trunc_pending = trunc_pending;
  st->old_durable = std::move(old_durable);
  files_[path] = st;
  if (!existed) {
    DirOp op{DirOp::kCreate, path, "", ParentDir(path), "", false, true, false, ""};
    pending_.push_back(std::move(op));
  }
  *out = std::make_unique<FaultWritable>(this, std::move(st), std::move(f));
  return Status::OK();
}

Status FaultInjectionEnv::NewWritableFile(const std::string& path,
                                          std::unique_ptr<WritableFile>* out) {
  return Open(path, true, out);
}
Status FaultInjectionEnv::NewAppendableFile(const std::string& path,
                                            std::unique_ptr<WritableFile>* out) {
  return Open(path, false, out);
}
Status FaultInjectionEnv::NewSequentialFile(const std::string& path,
                                            std::unique_ptr<SequentialFile>* out) {
  return base_->NewSequentialFile(path, out);
}
Status FaultInjectionEnv::LockFile(const std::string& path, std::unique_ptr<FileLock>* out) {
  return base_->LockFile(path, out);
}
uint64_t FaultInjectionEnv::FileSize(const std::string& path) { return base_->FileSize(path); }
Status FaultInjectionEnv::List(const std::string& dir, std::vector<std::string>* out) {
  return base_->List(dir, out);
}

Status FaultInjectionEnv::Truncate(const std::string& path, uint64_t size) {
  std::lock_guard<std::mutex> lock(mu_);
  auto it = files_.find(path);
  std::string old;
  bool need_old = it != files_.end() && !it->second->trunc_pending && size < it->second->synced;
  if (need_old) {
    Status d = DurableBytes(path, &old);
    if (!d.ok()) return d;
  }
  Status s = base_->Truncate(path, size);
  if (s.ok() && it != files_.end()) {
    FileState& st = *it->second;
    if (need_old) {
      st.trunc_pending = true;
      st.old_durable = std::move(old);
    }
    st.len = std::min(st.len, size);
    st.synced = std::min(st.synced, size);
  }
  return s;
}

Status FaultInjectionEnv::Rename(const std::string& from, const std::string& to) {
  std::lock_guard<std::mutex> lock(mu_);
  DirOp op{DirOp::kRename, to, from, ParentDir(to), ParentDir(from), false, false, false, ""};
  op.b_synced = op.dir_a == op.dir_b;  // one SyncDir covers both
  if (Exists(to)) {
    Status s = DurableBytes(to, &op.old_bytes);
    if (!s.ok()) return s;
    op.had_old = true;
  }
  Status s = base_->Rename(from, to);
  if (!s.ok()) return s;
  auto it = files_.find(from);
  if (it != files_.end()) {
    files_[to] = it->second;
    files_.erase(from);
  } else {
    files_.erase(to);
  }
  pending_.push_back(std::move(op));
  return Status::OK();
}

Status FaultInjectionEnv::Remove(const std::string& path) {
  std::lock_guard<std::mutex> lock(mu_);
  DirOp op{DirOp::kRemove, path, "", ParentDir(path), "", false, true, true, ""};
  Status s = DurableBytes(path, &op.old_bytes);
  if (!s.ok()) return base_->Remove(path);  // nothing to restore (e.g. missing): plain passthrough
  s = base_->Remove(path);
  if (!s.ok()) return s;
  files_.erase(path);
  pending_.push_back(std::move(op));
  return Status::OK();
}

Status FaultInjectionEnv::SyncDir(const std::string& dir) {
  std::lock_guard<std::mutex> lock(mu_);
  Status s = base_->SyncDir(dir);
  if (!s.ok()) return s;
  for (DirOp& op : pending_) {
    if (op.dir_a == dir) op.a_synced = true;
    if (op.kind == DirOp::kRename && op.dir_b == dir) op.b_synced = true;
  }
  std::erase_if(pending_, [](const DirOp& op) { return op.a_synced && op.b_synced; });
  return Status::OK();
}

Status FaultInjectionEnv::SimulatePowerLoss(uint64_t seed, bool keep_unsynced_prefix) {
  std::lock_guard<std::mutex> lock(mu_);
  uint64_t i = 0;
  for (auto& [path, st] : files_) {
    ++i;
    if (!Exists(path)) continue;
    if (st->trunc_pending) {
      bool restore = truncate_loss_ == TruncateLoss::kAlwaysRestore ||
                     (splitmix64(seed ^ splitmix64(i + 0x7472756eULL)) & 1) != 0;
      std::string old = std::move(st->old_durable);
      st->trunc_pending = false;
      st->old_durable.clear();
      if (restore) {
        Status s = WriteAll(path, old);
        if (!s.ok()) return s;
        st->len = st->synced = old.size();
        continue;
      }
    }
    uint64_t keep = st->synced;
    if (keep_unsynced_prefix && st->len > st->synced) {
      uint64_t unsynced = st->len - st->synced;
      keep += splitmix64(seed + splitmix64(i)) % (unsynced + 1);
    }
    if (keep < base_->FileSize(path)) {
      Status s = base_->Truncate(path, keep);
      if (!s.ok()) return s;
    }
    st->len = st->synced = keep;
  }
  for (auto it = pending_.rbegin(); it != pending_.rend(); ++it) {
    Status s;
    switch (it->kind) {
      case DirOp::kCreate:
        if (Exists(it->path)) s = base_->Remove(it->path);
        files_.erase(it->path);
        break;
      case DirOp::kRename:
        if (Exists(it->path)) s = base_->Rename(it->path, it->from);
        if (auto f = files_.find(it->path); f != files_.end()) {
          files_[it->from] = f->second;
          files_.erase(f);
        }
        if (s.ok() && it->had_old) s = WriteAll(it->path, it->old_bytes);
        break;
      case DirOp::kRemove:
        s = WriteAll(it->path, it->old_bytes);
        break;
    }
    if (!s.ok()) return s;
  }
  pending_.clear();
  // Every surviving file is now durable at its on-disk size (also renamed / restored ones).
  std::map<std::string, std::shared_ptr<FileState>> next;
  for (auto& [path, st] : files_) {
    if (!Exists(path)) continue;
    st->len = st->synced = base_->FileSize(path);
    next[path] = st;
  }
  files_ = std::move(next);
  return Status::OK();
}

}  // namespace vecdb
