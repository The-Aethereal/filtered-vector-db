#include "db/settings.h"

#include <algorithm>
#include <set>
#include <vector>

#include "core/bytes.h"
#include "storage/crc32c.h"
#include "storage/section_ids.h"
#include "storage/snapshot.h"

namespace vecdb {
namespace {

constexpr uint32_t kMagic = 0x4D434456;  // "VDCM"
// Version 1 was written by the 1.0.x command line tool only. It has no checksum, and its "cosine"
// means: vectors normalised by the tool and stored under the inner-product metric.
constexpr uint32_t kVersionCli = 1;
constexpr uint32_t kVersion = 2;
constexpr uint64_t kMaxBytes = 1 << 20;

Status ReadFile(Env* env, const std::string& path, std::vector<std::byte>* out) {
  std::unique_ptr<SequentialFile> f;
  if (Status s = env->NewSequentialFile(path, &f); !s.ok()) return s;
  out->resize(kMaxBytes);
  size_t n = 0;
  if (Status s = f->Read(*out, &n); !s.ok()) return s;
  if (n == kMaxBytes) return Status::Corruption(path + ": too large");
  out->resize(n);
  return Status::OK();
}

Result<Settings> Parse(const std::string& path, std::span<const std::byte> all) {
  const auto bad = [&](const std::string& why) {
    return Status::Corruption(path + ": " + why +
                              " (if the database has a snapshot, moving this file away makes the "
                              "settings come from there)");
  };
  ByteReader head(all);
  const uint32_t magic = head.u32(), version = head.u32();
  if (!head.ok() || magic != kMagic) return bad("not a vecdb settings file");
  if (version != kVersionCli && version != kVersion)
    return bad("unsupported version " + std::to_string(version));
  if (version == kVersion) {
    if (all.size() < 12) return bad("truncated");
    ByteReader tail(all.last(4));
    all = all.first(all.size() - 4);
    if (tail.u32() != crc32c(all)) return bad("checksum mismatch");
  }
  ByteReader r(all.subspan(8));
  Settings s;
  s.dim = r.u32();
  const uint32_t metric = r.u32();
  s.hnsw.M = r.u32();
  s.hnsw.M0 = r.u32();
  s.hnsw.ef_construction = r.u32();
  s.hnsw.seed = r.u64();
  const uint32_t n = r.u32();
  if (n > kMaxAttrs) return bad("too many attributes");
  for (uint32_t i = 0; i < n && r.ok(); ++i) s.schema.attrs.push_back(r.str());
  if (!r.done() || s.dim == 0 || metric > static_cast<uint32_t>(Metric::Cosine) ||
      !validate_hnsw_params(s.hnsw).ok())
    return bad("malformed");
  s.metric = static_cast<Metric>(metric);
  s.normalized = version == kVersionCli && s.metric == Metric::Cosine;
  return s;
}

// The parts of a snapshot that repeat the settings; each section is checked by its own CRC.
Result<Settings> FromSnapshot(Env* env, const std::string& path) {
  auto rr = SectionReader::open(env, path);
  if (is_error(rr)) return std::get<Status>(rr);
  SectionReader& r = std::get<SectionReader>(rr);
  const auto section = [&](uint32_t id, std::vector<std::byte>* b) {
    b->resize(r.size(id));
    return r.read(id, *b);
  };
  std::vector<std::byte> hnsw, schema, meta;
  if (Status s = section(kSecHnswMeta, &hnsw); !s.ok()) return s;
  if (Status s = section(kSecMetaSchema, &schema); !s.ok()) return s;
  if (Status s = section(kSecDbMeta, &meta); !s.ok()) return s;
  Settings s;
  ByteReader h(hnsw), c(schema), m(meta);
  s.dim = h.u32();
  s.hnsw.M = h.u32();
  s.hnsw.M0 = h.u32();
  s.hnsw.ef_construction = h.u32();
  s.hnsw.seed = h.u64();
  const uint32_t n = c.u32();
  for (uint32_t i = 0; i < n && c.ok(); ++i) s.schema.attrs.push_back(c.str());
  const uint32_t dim = m.u32(), metric = m.u32();
  if (!h.ok() || !c.done() || !m.ok() || dim != s.dim || dim == 0 ||
      metric > static_cast<uint32_t>(Metric::Cosine) || !validate_hnsw_params(s.hnsw).ok())
    return Status::Corruption("snapshot settings: " + path);
  s.metric = static_cast<Metric>(metric);
  return s;
}

}  // namespace

Result<Settings> read_settings(Env* env, const std::string& dir) {
  const std::string path = dir + "/" + kSettingsFile;
  std::vector<std::byte> bytes;
  Status s = ReadFile(env, path, &bytes);
  if (s.ok()) return Parse(path, bytes);
  if (s.code() != Status::Code::kNotFound) return s;

  std::vector<std::string> names;
  s = env->List(dir, &names);
  if (!s.ok() && s.code() != Status::Code::kNotFound) return s;  // no directory: no database
  bool has_log = false;
  for (auto it = names.rbegin(); it != names.rend(); ++it) {  // List sorts: newest snapshot first
    has_log = has_log || (it->rfind("wal-", 0) == 0 && it->ends_with(".log"));
    if (it->rfind("snap-", 0) != 0 || !it->ends_with(".bin")) continue;
    has_log = true;
    auto r = FromSnapshot(env, dir + "/" + *it);
    if (!is_error(r)) return r;
  }
  if (!has_log) return Status::NotFound("no database in " + dir);
  return Status::InvalidArgument(
      "the database in " + dir +
      " was written by 1.0.1 or older, which did not record its settings: open it once with its "
      "dimension, metric and attribute names, and they are kept from then on");
}

Status write_settings(Env* env, const std::string& dir, const Settings& s) {
  ByteWriter w;
  w.u32(kMagic);
  w.u32(kVersion);
  w.u32(s.dim);
  w.u32(static_cast<uint32_t>(s.metric));
  w.u32(s.hnsw.M);
  w.u32(s.hnsw.M0);
  w.u32(s.hnsw.ef_construction);
  w.u64(s.hnsw.seed);
  w.u32(static_cast<uint32_t>(s.schema.attrs.size()));
  for (const auto& a : s.schema.attrs) w.str(a);
  w.u32(crc32c(w.view()));

  const std::string path = dir + "/" + kSettingsFile, tmp = path + ".tmp";
  std::unique_ptr<WritableFile> f;
  Status st = env->NewWritableFile(tmp, &f);
  if (st.ok()) st = f->Append(w.view());
  if (st.ok()) st = f->Sync();
  if (st.ok()) st = f->Close();
  if (st.ok()) st = env->Rename(tmp, path);
  if (st.ok()) st = env->SyncDir(dir);
  return st;
}

Status validate_new_schema(const Schema& schema) {
  std::set<std::string> seen;
  for (const auto& name : schema.attrs) {
    if (name.empty()) return Status::InvalidArgument("attribute names must not be empty");
    if (!seen.insert(name).second)
      return Status::InvalidArgument("attribute name '" + name + "' is given twice");
  }
  return Status::OK();
}

}  // namespace vecdb
