// WAL segment reader and replay loop. Format and reader rule: docs/wal_format.md §3–§5.
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <string>

#include "storage/crc32c.h"
#include "storage/wal.h"

namespace vecdb {
namespace {

constexpr uint64_t kHeaderBytes = 28;    // versions 1 and 2
constexpr uint64_t kHeaderBytesV3 = 32;  // + u32 schema CRC
constexpr uint64_t kRecHeader = 9;

uint16_t U16(const std::byte* p) {
  return static_cast<uint16_t>(std::to_integer<uint16_t>(p[0]) |
                               (std::to_integer<uint16_t>(p[1]) << 8));
}
uint32_t U32(const std::byte* p) {
  uint32_t v = 0;
  for (int i = 3; i >= 0; --i) v = (v << 8) | std::to_integer<uint32_t>(p[i]);
  return v;
}
uint64_t U64(const std::byte* p) {
  uint64_t v = 0;
  for (int i = 7; i >= 0; --i) v = (v << 8) | std::to_integer<uint64_t>(p[i]);
  return v;
}

bool AllZero(const std::byte* p, uint64_t n) {
  return std::all_of(p, p + n, [](std::byte b) { return b == std::byte{0}; });
}

enum class Kind { Good, Torn, Invalid };

// Classifies the record at `off` (at least 9 bytes must remain). expect_lsn = previous lsn + 1.
// On Good, *end is the offset just past the record.
Kind Classify(const std::vector<std::byte>& d, uint64_t off, uint32_t dim, uint64_t expect_lsn,
              uint64_t* end) {
  const std::byte* h = d.data() + off;
  const uint64_t len = U32(h);
  if (off + kRecHeader + len > d.size()) return Kind::Torn;  // short payload
  const std::span<const std::byte> all(d);
  uint32_t crc = crc32c(all.subspan(off, 4));
  crc = crc32c_extend(crc, all.subspan(off + 8, 1 + len));
  if (crc != U32(h + 4)) return Kind::Torn;
  // CRC is right: the bytes are what a writer wrote, so anything wrong now is Invalid.
  const auto type = std::to_integer<uint8_t>(h[8]);
  const std::byte* p = h + kRecHeader;
  if (type == static_cast<uint8_t>(RecType::Delete)) {
    if (len != 16) return Kind::Invalid;
  } else if (type == static_cast<uint8_t>(RecType::Insert)) {
    const uint64_t fixed = 18 + 4 * uint64_t{dim};
    if (len < fixed) return Kind::Invalid;
    const uint16_t n = U16(p + 16 + 4 * uint64_t{dim});
    if (n > kMaxAttrs || len != fixed + 6 * uint64_t{n}) return Kind::Invalid;
    const std::byte* a = p + fixed;
    for (uint16_t i = 1; i < n; ++i) {
      if (U16(a + 6 * (i - 1)) >= U16(a + 6 * i)) return Kind::Invalid;
    }
  } else {
    return Kind::Invalid;
  }
  if (U64(p) != expect_lsn) return Kind::Invalid;
  *end = off + kRecHeader + len;
  return Kind::Good;
}

// True if some offset in (from, to] starts a CRC-valid record whose lsn is > last_lsn.
bool LaterValidRecord(const std::vector<std::byte>& d, uint64_t from, uint64_t to,
                      uint64_t last_lsn, uint64_t max_rec) {
  const std::span<const std::byte> all(d);
  for (uint64_t q = from + 1; q <= to && q + kRecHeader <= d.size(); ++q) {
    const uint64_t len = U32(d.data() + q);
    if (len < 8 || len > max_rec || q + kRecHeader + len > d.size()) continue;
    uint32_t crc = crc32c(all.subspan(q, 4));
    crc = crc32c_extend(crc, all.subspan(q + 8, 1 + len));
    if (crc == U32(d.data() + q + 4) && U64(d.data() + q + kRecHeader) > last_lsn) return true;
  }
  return false;
}

Status CorruptAt(const std::string& path, uint64_t off, const char* why) {
  return Status::Corruption(path + ": " + why + " at offset " + std::to_string(off));
}

}  // namespace

std::string wal_segment_name(uint64_t first_lsn) {
  char buf[40];
  std::snprintf(buf, sizeof buf, "wal-%020llu.log", static_cast<unsigned long long>(first_lsn));
  return buf;
}

Result<std::unique_ptr<WalReader>> WalReader::Open(Env* env, const std::string& path,
                                                   uint32_t dim) {
  if (env == nullptr) return Status::InvalidArgument("WAL env is null");
  std::unique_ptr<SequentialFile> f;
  Status s = env->NewSequentialFile(path, &f);
  if (!s.ok()) return s;
  std::unique_ptr<WalReader> r(new WalReader());
  r->dim_ = dim;
  // Read the whole segment (loop until EOF; size may change, so don't trust FileSize alone).
  r->data_.resize(std::max<uint64_t>(env->FileSize(path), 1 << 16));
  size_t total = 0;
  for (;;) {
    if (total == r->data_.size()) r->data_.resize(r->data_.size() * 2);
    size_t n = 0;
    s = f->Read(std::span<std::byte>(r->data_).subspan(total), &n);
    if (!s.ok()) return s;
    total += n;
    if (total < r->data_.size()) break;  // Read stops short only at EOF
  }
  r->data_.resize(total);
  s = r->Validate(path);
  if (!s.ok()) return s;
  return r;
}

Status WalReader::Validate(const std::string& path) {
  const auto& d = data_;
  // Header. Fewer than 28 bytes or all zero: nothing in this segment was ever acked (the writer
  // syncs the header before the first ack) -> empty segment with a torn tail.
  if (d.size() < kHeaderBytes || AllZero(d.data(), kHeaderBytes)) {
    if (d.size() >= kHeaderBytes && !AllZero(d.data(), d.size())) {
      return CorruptAt(path, 0, "zero header followed by data");
    }
    state_ = d.empty() ? TailState::Clean : TailState::TornTail;
    valid_ = 0;
    return Status::OK();
  }
  if (std::memcmp(d.data(), "VDBWAL01", 8) != 0) return CorruptAt(path, 0, "bad magic");
  // Version 1 stored a u32 (high half zero); version 2 uses the high half for the metric; version 3
  // adds a schema CRC before the header CRC.
  const uint16_t version = U16(d.data() + 8), metric = U16(d.data() + 10);
  header_bytes_ = version == 3 ? kHeaderBytesV3 : kHeaderBytes;
  if (d.size() < header_bytes_) {  // torn version 3 header: nothing was acked, as above
    state_ = TailState::TornTail;
    valid_ = 0;
    return Status::OK();
  }
  const uint64_t crc_at = header_bytes_ - 4;
  if (crc32c(std::span<const std::byte>(d).subspan(0, crc_at)) != U32(d.data() + crc_at)) {
    return CorruptAt(path, crc_at, "bad header crc");
  }
  if (version != 2 && version != 3 && !(version == 1 && metric == 0)) {
    return CorruptAt(path, 8, "unsupported version");
  }
  if (version >= 2) metric_ = metric;
  if (version == 3) schema_crc_ = U32(d.data() + 24);
  if (U32(d.data() + 12) != dim_) {
    return Status::InvalidArgument(path + ": WAL dim " + std::to_string(U32(d.data() + 12)) +
                                   " != " + std::to_string(dim_));
  }
  first_lsn_ = U64(d.data() + 16);
  if (first_lsn_ == 0) return CorruptAt(path, 16, "first_lsn is 0");
  last_lsn_ = first_lsn_ - 1;

  const uint64_t max_rec = wal_max_record_bytes(dim_);
  uint64_t off = header_bytes_;
  while (off < d.size()) {
    const uint64_t remain = d.size() - off;
    bool torn = remain < kRecHeader;  // rule 1
    if (!torn) {
      const uint64_t len = U32(d.data() + off);
      if (len > max_rec) {  // rule 2
        if (remain >= kRecHeader + max_rec) return CorruptAt(path, off, "payload_len too large");
        torn = true;  // the payload must run past EOF: a short payload
      } else {
        uint64_t end = 0;
        const Kind k = Classify(d, off, dim_, last_lsn_ + 1, &end);
        if (k == Kind::Invalid) return CorruptAt(path, off, "invalid record (crc ok)");  // rule 3
        if (k == Kind::Good) {
          last_lsn_ += 1;
          off = end;
          continue;
        }
        // rule 4: a torn record must be the last thing in the file (only zeros after it).
        const uint64_t rec_end = std::min<uint64_t>(off + kRecHeader + len, d.size());
        if (!AllZero(d.data() + rec_end, d.size() - rec_end)) {
          return CorruptAt(path, off, "bad record followed by data");
        }
        torn = true;
      }
    }
    // Candidate torn tail. A real one is at most one partial record: the non-zero part of the
    // tail must fit in 9 + MAX_RECORD_BYTES (trailing zeros from a file extended but not written
    // don't count), and no later CRC-valid record with a higher lsn may exist.
    uint64_t last_nz = d.size();
    while (last_nz > off && d[last_nz - 1] == std::byte{0}) --last_nz;
    if (last_nz - off > kRecHeader + max_rec) return CorruptAt(path, off, "tail too long");
    if (LaterValidRecord(d, off, last_nz, last_lsn_, max_rec)) {
      return CorruptAt(path, off, "valid record after a bad one");
    }
    state_ = TailState::TornTail;
    break;
  }
  valid_ = off;
  pos_ = header_bytes_;
  return Status::OK();
}

std::optional<WalRecord> WalReader::Next() {
  if (valid_ == 0 || pos_ >= valid_) return std::nullopt;
  const std::byte* h = data_.data() + pos_;
  const uint64_t len = U32(h);
  const std::byte* p = h + kRecHeader;
  WalRecord r;
  r.type = static_cast<RecType>(std::to_integer<uint8_t>(h[8]));
  r.lsn = U64(p);
  r.id = U64(p + 8);
  if (r.type == RecType::Insert) {
    r.vec.resize(dim_);
    for (uint32_t i = 0; i < dim_; ++i) {
      const uint32_t bits = U32(p + 16 + 4 * size_t{i});
      std::memcpy(&r.vec[i], &bits, sizeof bits);
    }
    const std::byte* a = p + 16 + 4 * size_t{dim_};
    const uint16_t n = U16(a);
    r.attrs.resize(n);
    for (uint16_t i = 0; i < n; ++i) r.attrs[i] = {U16(a + 2 + 6 * i), U32(a + 4 + 6 * i)};
  }
  pos_ += kRecHeader + len;
  return r;
}

TailState WalReader::state() const { return state_; }
uint64_t WalReader::valid_bytes() const { return valid_; }

Status ReplayWal(Env* env, const std::string& dir, uint32_t dim, uint64_t after_lsn,
                 const std::function<Status(const WalRecord&)>& apply, WalReplayResult* out,
                 std::optional<uint16_t> metric, std::optional<uint32_t> schema_crc) {
  *out = WalReplayResult{};
  out->last_lsn = after_lsn;
  std::vector<std::string> names;
  Status s = env->List(dir, &names);
  if (!s.ok()) return s;
  // wal-<20 digits>.log; zero padding makes lexical order = LSN order. List() sorts.
  std::vector<std::pair<uint64_t, std::string>> segs;
  for (const auto& n : names) {
    if (n.size() != 28 || n.rfind("wal-", 0) != 0 || n.substr(24) != ".log") continue;
    const std::string digits = n.substr(4, 20);
    if (!std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; })) {
      continue;
    }
    uint64_t first = 0;  // 20 digits can exceed u64: skip such a name instead of throwing
    if (std::from_chars(digits.data(), digits.data() + digits.size(), first).ec != std::errc()) {
      continue;
    }
    segs.emplace_back(first, n);
  }
  std::sort(segs.begin(), segs.end());

  uint64_t next = 0;  // lsn the next segment must start at (0: not known yet)
  for (size_t i = 0; i < segs.size(); ++i) {
    const auto& [name_lsn, name] = segs[i];
    const bool newest = i + 1 == segs.size();
    const std::string path = dir + "/" + name;
    auto rr = WalReader::Open(env, path, dim);
    if (is_error(rr)) return std::get<Status>(rr);
    WalReader& r = *std::get<std::unique_ptr<WalReader>>(rr);
    if (r.valid_bytes() == 0) {  // not even a valid header: nothing in it was ever acked
      if (!newest) return Status::Corruption(path + ": empty or torn header in older segment");
      s = env->Remove(path);
      if (!s.ok()) return s;
      s = env->SyncDir(dir);
      if (!s.ok()) return s;
      out->newest_tail = r.file_bytes() == 0 ? TailState::Clean : TailState::TornTail;
      out->truncated_bytes = r.file_bytes();
      break;
    }
    if (metric && r.metric() && *r.metric() != *metric) {
      return Status::InvalidArgument(path + ": WAL metric " + std::to_string(*r.metric()) + " != " +
                                     std::to_string(*metric) + " (0 = l2, 1 = ip, 2 = cosine)");
    }
    if (schema_crc && r.schema_crc() && *r.schema_crc() != *schema_crc) {
      return Status::InvalidArgument(
          path +
          ": attribute names or their order differ from the ones this database was written with");
    }
    if (r.first_lsn() != name_lsn) return Status::Corruption(path + ": header lsn != file name");
    if (next == 0) {
      if (r.first_lsn() > after_lsn + 1) {
        return Status::Corruption(path + ": WAL starts at lsn " + std::to_string(r.first_lsn()) +
                                  ", but the snapshot ends at " + std::to_string(after_lsn));
      }
    } else if (r.first_lsn() != next) {
      return Status::Corruption(path + ": lsn gap, expected first_lsn " + std::to_string(next));
    }
    if (r.state() == TailState::TornTail && !newest) {
      return Status::Corruption(path + ": torn tail in an older segment at offset " +
                                std::to_string(r.valid_bytes()));
    }
    while (auto rec = r.Next()) {
      if (rec->lsn <= after_lsn) continue;
      s = apply(*rec);
      if (!s.ok()) return s;
      ++out->applied;
    }
    next = r.last_lsn() + 1;
    out->last_lsn = std::max(out->last_lsn, r.last_lsn());
    if (newest) {
      out->newest_segment = name;
      out->newest_tail = r.state();
      if (r.state() == TailState::TornTail) {
        out->truncated_bytes = r.file_bytes() - r.valid_bytes();
        s = env->Truncate(path, r.valid_bytes());
        if (!s.ok()) return s;
        // A truncate is not durable until the file is fsynced. Without this, a power loss after
        // the next segment is acked could bring the torn tail back into what is then an OLDER
        // segment, which the reader rule calls corruption.
        std::unique_ptr<WritableFile> f;
        s = env->NewAppendableFile(path, &f);
        if (s.ok()) s = f->Sync();
        if (s.ok()) {
          s = f->Close();
        } else {
          (void)f->Close();
        }
        if (!s.ok()) return s;
      }
    }
  }
  return Status::OK();
}

}  // namespace vecdb
