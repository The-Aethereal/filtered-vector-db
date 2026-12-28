// WAL segment writer. Format: docs/wal_format.md.
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "storage/crc32c.h"
#include "storage/wal.h"

namespace vecdb {
namespace {

constexpr size_t kMaxHeaderBytes = 32;  // version 3; versions 1 and 2 have 28
constexpr size_t kRecordHeaderBytes = 9;

void PutU8(std::vector<std::byte>& b, uint8_t v) { b.push_back(static_cast<std::byte>(v)); }
void PutU16(std::vector<std::byte>& b, uint16_t v) {
  for (int i = 0; i < 2; ++i) PutU8(b, static_cast<uint8_t>(v >> (8 * i)));
}
void PutU32(std::vector<std::byte>& b, uint32_t v) {
  for (int i = 0; i < 4; ++i) PutU8(b, static_cast<uint8_t>(v >> (8 * i)));
}
void PutU64(std::vector<std::byte>& b, uint64_t v) {
  for (int i = 0; i < 8; ++i) PutU8(b, static_cast<uint8_t>(v >> (8 * i)));
}
void PutF32(std::vector<std::byte>& b, float f) {
  uint32_t bits;
  std::memcpy(&bits, &f, sizeof bits);
  PutU32(b, bits);
}
void StoreU32(std::byte* p, uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = static_cast<std::byte>(static_cast<uint8_t>(v >> (8 * i)));
}

}  // namespace

Result<std::unique_ptr<WalWriter>> WalWriter::Create(Env* env, const std::string& path,
                                                     uint32_t dim, uint64_t first_lsn,
                                                     SyncPolicy policy,
                                                     std::optional<uint16_t> metric,
                                                     std::optional<uint32_t> schema_crc) {
  if (env == nullptr) return Status::InvalidArgument("WAL env is null");
  if (first_lsn < 1) return Status::InvalidArgument("WAL first_lsn must be >= 1");
  if (schema_crc && !metric) return Status::InvalidArgument("WAL schema_crc needs a metric");

  std::unique_ptr<WritableFile> file;
  Status s = env->NewWritableFile(path, &file);
  if (!s.ok()) return s;

  std::vector<std::byte> h;
  h.reserve(kMaxHeaderBytes);
  for (char c : std::string("VDBWAL01")) PutU8(h, static_cast<uint8_t>(c));
  PutU16(h, schema_crc ? 3 : metric ? 2 : 1);  // version
  PutU16(h, metric.value_or(0));  // v2: metric; v1: zero (the high half of its u32 version)
  PutU32(h, dim);
  PutU64(h, first_lsn);
  if (schema_crc) PutU32(h, *schema_crc);
  PutU32(h, crc32c(h));  // CRC of everything above
  s = file->Append(h);
  if (!s.ok()) return s;
  s = file->Sync();
  if (!s.ok()) return s;

  std::string dir = std::filesystem::path(path).parent_path().string();
  if (dir.empty()) dir = ".";
  s = env->SyncDir(dir);
  if (!s.ok()) return s;

  return std::unique_ptr<WalWriter>(new WalWriter(std::move(file), dim, first_lsn, policy));
}

uint32_t schema_crc(const Schema& schema) {
  std::vector<std::byte> b;
  for (const std::string& name : schema.attrs) {
    PutU32(b, static_cast<uint32_t>(name.size()));
    for (char c : name) PutU8(b, static_cast<uint8_t>(c));
  }
  return crc32c(b);
}

WalWriter::~WalWriter() {
  if (file_) (void)file_->Close();  // no sync, by design
}

uint64_t WalWriter::last_lsn() const { return next_lsn_ - 1; }

Status WalWriter::SyncFile() {
  Status s = file_->Sync();
  if (!s.ok()) {
    poison_ = Status::IOError("WAL writer poisoned by sync failure: " + s.ToString());
    return s;
  }
  unsynced_ = 0;
  return Status::OK();
}

Status WalWriter::Sync() {
  if (!poison_.ok()) return poison_;
  if (unsynced_ == 0) return Status::OK();
  return SyncFile();
}

Status WalWriter::Append(const WalRecord& rec, bool more) {
  if (!poison_.ok()) return poison_;
  if (rec.lsn != next_lsn_) {
    return Status::InvalidArgument("WAL lsn " + std::to_string(rec.lsn) + " != expected " +
                                   std::to_string(next_lsn_));
  }

  std::vector<std::byte> payload;
  if (rec.type == RecType::Insert) {
    if (rec.vec.size() != dim_) return Status::InvalidArgument("WAL insert: vector size != dim");
    if (rec.attrs.size() > kMaxAttrs) return Status::InvalidArgument("WAL insert: too many attrs");
    for (size_t i = 1; i < rec.attrs.size(); ++i) {
      if (rec.attrs[i - 1].attr >= rec.attrs[i].attr) {
        return Status::InvalidArgument("WAL insert: attrs not strictly increasing");
      }
    }
    payload.reserve(18 + 4 * size_t{dim_} + 6 * rec.attrs.size());
    PutU64(payload, rec.lsn);
    PutU64(payload, rec.id);
    for (float f : rec.vec) PutF32(payload, f);
    PutU16(payload, static_cast<uint16_t>(rec.attrs.size()));
    for (const AttrValue& a : rec.attrs) {
      PutU16(payload, a.attr);
      PutU32(payload, a.value);
    }
  } else if (rec.type == RecType::Delete) {
    if (!rec.vec.empty() || !rec.attrs.empty()) {
      return Status::InvalidArgument("WAL delete: vec/attrs must be empty");
    }
    payload.reserve(16);
    PutU64(payload, rec.lsn);
    PutU64(payload, rec.id);
  } else {
    return Status::InvalidArgument("WAL: unknown record type");
  }

  // Record = payload_len u32 | crc u32 | type u8 | payload; crc covers len ‖ type ‖ payload.
  std::vector<std::byte> buf;
  buf.reserve(kRecordHeaderBytes + payload.size());
  PutU32(buf, static_cast<uint32_t>(payload.size()));
  PutU32(buf, 0);  // crc placeholder
  PutU8(buf, static_cast<uint8_t>(rec.type));
  buf.insert(buf.end(), payload.begin(), payload.end());
  std::span<const std::byte> all(buf);
  uint32_t crc = crc32c(all.subspan(0, 4));
  crc = crc32c_extend(crc, all.subspan(8));
  StoreU32(buf.data() + 4, crc);

  Status s = file_->Append(buf);
  if (!s.ok()) {
    poison_ = Status::IOError("WAL writer poisoned by append failure: " + s.ToString());
    return s;
  }
  ++next_lsn_;
  ++unsynced_;

  if (!more && (policy_ == SyncPolicy::EveryRecord ||
                (policy_ == SyncPolicy::EveryN && unsynced_ >= kWalSyncEveryN))) {
    return SyncFile();
  }
  return Status::OK();
}

}  // namespace vecdb
