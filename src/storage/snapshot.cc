// Snapshot writer / reader. Format: docs/snapshot_format.md.
#include "storage/snapshot.h"

#include <algorithm>
#include <cstdio>

#include "core/bytes.h"
#include "storage/crc32c.h"

namespace vecdb {
namespace {

constexpr char kMagic[8] = {'V', 'D', 'B', 'S', 'N', 'A', 'P', '1'};
constexpr uint32_t kVersion = 1;
constexpr size_t kHeaderBytes = 8 + 4 + 4 + 8;  // magic, version, section count, last_lsn
constexpr size_t kEntryBytes = 4 + 4 + 8 + 8;   // id, crc, offset, size
constexpr uint32_t kMaxSections = 4096;         // sanity bound when reading a damaged header

std::span<const std::byte> MagicBytes() { return std::as_bytes(std::span<const char>(kMagic)); }

}  // namespace

void SectionWriter::add(uint32_t id, std::span<const std::byte> bytes) {
  sections_.push_back({id, std::vector<std::byte>(bytes.begin(), bytes.end())});
}

Status SectionWriter::commit(Env* env, const std::string& dir, uint64_t last_lsn) {
  if (env == nullptr) return Status::InvalidArgument("snapshot env is null");
  std::sort(sections_.begin(), sections_.end(),
            [](const Entry& a, const Entry& b) { return a.id < b.id; });
  for (size_t i = 1; i < sections_.size(); ++i)
    if (sections_[i].id == sections_[i - 1].id)
      return Status::InvalidArgument("duplicate snapshot section id " +
                                     std::to_string(sections_[i].id));

  ByteWriter h;
  h.bytes(MagicBytes());
  h.u32(kVersion);
  h.u32(static_cast<uint32_t>(sections_.size()));
  h.u64(last_lsn);
  uint64_t offset = kHeaderBytes + sections_.size() * kEntryBytes + 4;
  for (const Entry& e : sections_) {
    h.u32(e.id);
    h.u32(crc32c(e.bytes));
    h.u64(offset);
    h.u64(e.bytes.size());
    offset += e.bytes.size();
  }
  h.u32(crc32c(h.view()));  // table CRC: covers header + table

  char name[64];
  std::snprintf(name, sizeof name, "/snap-%020llu.bin", static_cast<unsigned long long>(last_lsn));
  const std::string tmp = dir + "/snap.tmp", final_path = dir + name;

  std::unique_ptr<WritableFile> f;
  Status s = env->NewWritableFile(tmp, &f);
  if (!s.ok()) return s;
  s = f->Append(h.view());
  for (size_t i = 0; s.ok() && i < sections_.size(); ++i)
    if (!sections_[i].bytes.empty()) s = f->Append(sections_[i].bytes);
  if (s.ok()) s = f->Sync();
  if (s.ok()) {
    s = f->Close();
  } else {
    (void)f->Close();
  }
  if (s.ok()) s = env->Rename(tmp, final_path);
  if (s.ok()) s = env->SyncDir(dir);
  if (!s.ok()) (void)env->Remove(tmp);  // best effort; a leftover snap.tmp is ignored by recovery
  return s;
}

namespace {

// Reads exactly dst.size() bytes or reports Corruption (file shorter than its header says).
Status ReadExact(SequentialFile* f, std::span<std::byte> dst, const std::string& path) {
  size_t n = 0;
  Status s = f->Read(dst, &n);
  if (!s.ok()) return s;
  if (n != dst.size()) return Status::Corruption("snapshot truncated: " + path);
  return Status::OK();
}

}  // namespace

Result<SectionReader> SectionReader::open(Env* env, const std::string& path) {
  if (env == nullptr) return Status::InvalidArgument("snapshot env is null");
  SectionReader r;
  r.env_ = env;
  r.path_ = path;
  Status s = env->NewSequentialFile(path, &r.file_);
  if (!s.ok()) return s;
  const uint64_t file_size = env->FileSize(path);

  std::vector<std::byte> head(kHeaderBytes);
  s = ReadExact(r.file_.get(), head, path);
  if (!s.ok()) return s;
  // The header was readable, so the file is not empty: a 0 size means stat failed (an I/O error,
  // not corruption: the caller must not quarantine the snapshot).
  if (file_size == 0) return Status::IOError("cannot stat snapshot: " + path);
  ByteReader hr(head);
  if (hr.bytes(8).size() != 8 || std::memcmp(head.data(), kMagic, 8) != 0)
    return Status::Corruption("bad snapshot magic: " + path);
  const uint32_t version = hr.u32(), count = hr.u32();
  r.last_lsn_ = hr.u64();
  if (version != kVersion) return Status::Corruption("unsupported snapshot version: " + path);
  if (count > kMaxSections) return Status::Corruption("bad snapshot section count: " + path);

  std::vector<std::byte> table(size_t{count} * kEntryBytes + 4);
  s = ReadExact(r.file_.get(), table, path);
  if (!s.ok()) return s;
  uint32_t crc = crc32c(head);
  crc = crc32c_extend(crc, std::span<const std::byte>(table).first(table.size() - 4));
  ByteReader tr(table);
  std::vector<Entry> entries;
  for (uint32_t i = 0; i < count; ++i) {
    Entry e;
    e.id = tr.u32();
    e.crc = tr.u32();
    e.offset = tr.u64();
    e.size = tr.u64();
    entries.push_back(e);
  }
  if (tr.u32() != crc) return Status::Corruption("snapshot header/table CRC mismatch: " + path);

  // Sections are contiguous, in ascending id order, and end exactly at the end of the file.
  uint64_t expect = kHeaderBytes + table.size();
  for (size_t i = 0; i < entries.size(); ++i) {
    if ((i > 0 && entries[i].id <= entries[i - 1].id) || entries[i].offset != expect ||
        entries[i].size > file_size - expect)
      return Status::Corruption("bad snapshot section table: " + path);
    expect += entries[i].size;
  }
  if (expect != file_size) return Status::Corruption("snapshot size mismatch: " + path);
  r.entries_ = std::move(entries);
  r.pos_ = kHeaderBytes + table.size();
  return r;
}

bool SectionReader::has(uint32_t id) const {
  return std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.id == id; });
}

uint64_t SectionReader::size(uint32_t id) const {
  for (const Entry& e : entries_)
    if (e.id == id) return e.size;
  return 0;
}

// One open file, read in order: a section at or after the current position is reached by skipping
// the gap through a small scratch buffer (no seek in SequentialFile); going backwards reopens.
Status SectionReader::read(uint32_t id, std::span<std::byte> dst) {
  const Entry* e = nullptr;
  for (const Entry& x : entries_)
    if (x.id == id) e = &x;
  if (e == nullptr) return Status::NotFound("snapshot section " + std::to_string(id));
  if (dst.size() != e->size)
    return Status::InvalidArgument("snapshot section " + std::to_string(id) + " has " +
                                   std::to_string(e->size) + " bytes, buffer has " +
                                   std::to_string(dst.size()));
  if (!file_ || e->offset < pos_) {
    file_.reset();
    pos_ = 0;
    Status s = env_->NewSequentialFile(path_, &file_);
    if (!s.ok()) return s;
  }
  Status s;
  if (e->offset > pos_) {
    std::vector<std::byte> scratch(size_t{1} << 16);
    while (s.ok() && pos_ < e->offset) {
      const size_t chunk =
          static_cast<size_t>(std::min<uint64_t>(scratch.size(), e->offset - pos_));
      s = ReadExact(file_.get(), std::span<std::byte>(scratch).first(chunk), path_);
      if (s.ok()) pos_ += chunk;
    }
  }
  if (s.ok()) s = ReadExact(file_.get(), dst, path_);
  if (!s.ok()) {
    file_.reset();  // position unknown now
    return s;
  }
  pos_ += dst.size();
  if (crc32c(dst) != e->crc)
    return Status::Corruption("snapshot section " + std::to_string(id) + " CRC mismatch: " + path_);
  return Status::OK();
}

}  // namespace vecdb
