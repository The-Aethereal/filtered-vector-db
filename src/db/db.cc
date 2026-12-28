// VecDB: open and recover, log-then-apply writes, search, checkpoint, compaction.
// Locks, in this order: writer_mutex (one writer at a time) -> state_mutex (searches share it, a
// change to memory takes it alone). Log writes, fsyncs, snapshots and rebuilds hold writer_mutex
// only, so searches never wait for a disk or for a rebuild.
#include "vecdb/db.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <shared_mutex>
#include <system_error>
#include <unordered_map>
#include <unordered_set>

#include "core/bytes.h"
#include "db/settings.h"
#include "meta/metadata_store.h"
#include "meta/roaring_util.h"
#include "query/strategies.h"
#include "roaring/roaring.hh"
#include "storage/posix_env.h"
#include "storage/section_ids.h"
#include "storage/snapshot.h"

namespace vecdb {
namespace {

constexpr uint32_t kMaxDim = 65536;  // HNSW load refuses more, so such a DB could never recover

// "snap-<20 digits>.bin" -> lsn; false for anything else (snap.tmp, *.bad, ...).
bool ParseSnapName(const std::string& n, uint64_t* lsn) {
  if (n.size() != 29 || n.rfind("snap-", 0) != 0 || n.substr(25) != ".bin") return false;
  const std::string digits = n.substr(5, 20);
  if (!std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; }))
    return false;
  return std::from_chars(digits.data(), digits.data() + digits.size(), *lsn).ec == std::errc();
}
// "wal-<20 digits>.log" -> first_lsn.
bool ParseWalName(const std::string& n, uint64_t* lsn) {
  if (n.size() != 28 || n.rfind("wal-", 0) != 0 || n.substr(24) != ".log") return false;
  const std::string digits = n.substr(4, 20);
  if (!std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; }))
    return false;
  return std::from_chars(digits.data(), digits.data() + digits.size(), *lsn).ec == std::errc();
}

// A NaN distance breaks the ordering every search relies on. A finite squared length rules it out:
// it means no NaN or infinite component, and no dot product that overflows to inf - inf.
bool UsableVector(std::span<const float> v) {
  float s = 0;
  for (float x : v) s += x * x;
  return std::isfinite(s);
}
constexpr char kBadVector[] = "has a NaN, infinite or too large component";

// Scales v to length 1 (an all-zero vector stays as it is).
void Normalize(std::vector<float>* v) {
  double n = 0;
  for (float x : *v) n += double{x} * x;
  if (n <= 0) return;
  const auto inv = static_cast<float>(1.0 / std::sqrt(n));
  for (float& x : *v) x *= inv;
}

// The settings to open with: `stored` wins, and what the caller did pass must agree with it.
Status CheckAgainstStored(const Options& o, const Settings& stored, const std::string& dir) {
  const auto differs = [&](const std::string& what) {
    return Status::InvalidArgument(what + " differ from the ones the database in " + dir +
                                   " was created with");
  };
  if (o.dim != 0) {
    if (o.dim != stored.dim)
      return Status::InvalidArgument("dim " + std::to_string(o.dim) + " != " +
                                     std::to_string(stored.dim) + ", the dimension of " + dir);
    // 1.0.x could only open a normalised cosine database as inner product: still allowed.
    if (o.metric != stored.metric && !(stored.normalized && o.metric == Metric::InnerProduct))
      return Status::InvalidArgument(std::string("metric ") + metric_name(o.metric) + " != " +
                                     metric_name(stored.metric) + ", the metric of " + dir);
  }
  if ((o.dim != 0 || !o.schema.attrs.empty()) && o.schema.attrs != stored.schema.attrs)
    return differs("attribute names or their order");
  return Status::OK();
}

// Everything in memory. Compact() builds a second one next to the first and swaps them.
struct State {
  std::unique_ptr<HnswIndex> index;
  std::unique_ptr<MetadataStore> meta;
  std::unordered_map<VecId, NodeId> id_to_node;  // live ids only
  std::vector<VecId> node_to_id;                 // every node, live or tombstone
  roaring::Roaring live;                         // live NodeIds

  Status Insert(VecId id, const float* vec, std::span<const AttrValue> attrs) {
    if (id_to_node.count(id)) return Status::AlreadyExists("id already live");
    const NodeId n = index->insert(vec);
    if (n != node_to_id.size()) return Status::Corruption("node id out of sync with id map");
    meta->put(n, attrs);
    node_to_id.push_back(id);
    id_to_node.emplace(id, n);
    live.add(n);
    return Status::OK();
  }
  Status Remove(VecId id) {
    auto it = id_to_node.find(id);
    if (it == id_to_node.end()) return Status::NotFound("id not live");
    live.remove(it->second);
    meta->erase(it->second);
    id_to_node.erase(it);
    return Status::OK();
  }
};

}  // namespace

struct VecDB::Impl {
  std::string dir;
  Settings cfg;
  SyncPolicy sync = SyncPolicy::EveryRecord;
  std::unique_ptr<Env> owned_env;
  Env* env = nullptr;
  std::unique_ptr<FileLock> dir_lock;  // declared before wal: released after it is destroyed
  DistFn dist = nullptr;
  State st;
  std::unique_ptr<WalWriter> wal;
  uint64_t last_lsn = 0;
  uint64_t wal_first_lsn = 1;  // first_lsn of the open WAL segment
  uint64_t snapshot_lsn = 0;   // last_lsn of the newest snapshot (0: none)
  // Automatic maintenance (Options::checkpoint_every, compact_at); guarded like `st`.
  uint64_t checkpoint_every = 0;
  double compact_at = 0;
  uint64_t retry_lsn = 0;  // after a failure: do not try again before this lsn
  Status maintenance;
  // Poison state: `poisoned` is the fast flag, `poison` (guarded by poison_mu) holds the cause.
  std::atomic<bool> poisoned{false};
  mutable std::mutex poison_mu;
  Status poison;  // ok until the first WAL failure
  // Serializes Insert, Remove, Checkpoint, Compact and Close; taken BEFORE state_mutex. Only its
  // holder may change `st`, so that holder can also read it without state_mutex.
  std::mutex writer_mutex;
  mutable std::shared_mutex state_mutex;  // guards `st`: Search shared, every change exclusive
  // Writer preference: glibc's shared_mutex favours readers, so a steady stream of searches can
  // starve Insert/Checkpoint forever. Exclusive lockers hold the turnstile while they wait; new
  // readers pass through it first, so they queue behind a waiting writer.
  mutable std::mutex turnstile;
  std::shared_lock<std::shared_mutex> ReadLock() const {
    { std::lock_guard<std::mutex> t(turnstile); }
    return std::shared_lock<std::shared_mutex>(state_mutex);
  }
  std::unique_lock<std::shared_mutex> WriteLock() const {
    std::lock_guard<std::mutex> t(turnstile);
    return std::unique_lock<std::shared_mutex>(state_mutex);
  }

  void SetPoison(const Status& s) {
    std::lock_guard<std::mutex> l(poison_mu);
    if (poison.ok()) poison = s;
    poisoned.store(true, std::memory_order_release);
  }
  Status GetPoison() const {
    if (!poisoned.load(std::memory_order_acquire)) return Status::OK();
    std::lock_guard<std::mutex> l(poison_mu);
    return poison;
  }
  bool closed = false;  // guarded by writer_mutex (Close)

  // The metric distances are computed with, which snapshots and WAL headers record.
  Metric stored_metric() const { return cfg.normalized ? Metric::InnerProduct : cfg.metric; }
  // Recorded in every WAL header, so a DB without a snapshot also refuses the wrong metric or
  // attribute names.
  uint16_t metric_tag() const { return static_cast<uint16_t>(stored_metric()); }
  uint32_t schema_tag() const { return schema_crc(cfg.schema); }

  // Empty in-memory state (before a recovery attempt).
  void Reset() {
    st = Empty(1024);
    last_lsn = snapshot_lsn = 0;
  }
  State Empty(size_t capacity) const {
    State e;
    e.index = std::make_unique<HnswIndex>(cfg.dim, cfg.hnsw, dist, capacity);
    e.meta = std::make_unique<MetadataStore>(cfg.schema);
    return e;
  }

  // `s` -> snap-<last_lsn>.bin (snap.tmp, Sync, Rename, SyncDir). Only reads `s`.
  Status WriteSnapshot(const State& s) const {
    SectionWriter w;
    s.index->save(w);
    s.meta->save(w);
    ByteWriter m;
    m.u32(cfg.dim);
    m.u32(static_cast<uint32_t>(stored_metric()));
    m.u32(static_cast<uint32_t>(cfg.schema.attrs.size()));
    m.u64(last_lsn);
    m.u64(s.node_to_id.size());
    w.add(kSecDbMeta, m.view());
    ByteWriter ids;
    for (VecId v : s.node_to_id) ids.u64(v);
    w.add(kSecDbIdMap, ids.view());
    roaring::Roaring live = s.live;  // a copy: searches may be reading the original
    live.runOptimize();
    std::vector<std::byte> lb(live.getSizeInBytes());
    live.write(reinterpret_cast<char*>(lb.data()));
    w.add(kSecDbLive, lb);
    return w.commit(env, dir, last_lsn);
  }

  // Replaces the in-memory state with the snapshot at `path`; any failure -> error (caller Resets).
  Status LoadSnapshot(const std::string& path) {
    auto rr = SectionReader::open(env, path);
    if (is_error(rr)) return std::get<Status>(rr);
    SectionReader& r = std::get<SectionReader>(rr);
    auto ir = HnswIndex::load(r, dist);
    if (is_error(ir)) return std::get<Status>(ir);
    auto mr = MetadataStore::load(r);
    if (is_error(mr)) return std::get<Status>(mr);
    auto bad = [&](const char* why) { return Status::Corruption(std::string(why) + ": " + path); };
    // A good snapshot opened with different Options is the caller's mistake, not corruption: the
    // snapshot must stay in place (Recover renames corrupt ones to *.bad).
    auto mismatch = [&](const char* why) {
      return Status::InvalidArgument(std::string(why) + ": " + path);
    };
    if (!r.has(kSecDbMeta) || !r.has(kSecDbIdMap) || !r.has(kSecDbLive))
      return bad("snapshot lacks db sections");
    std::vector<std::byte> mb(r.size(kSecDbMeta));
    if (Status s = r.read(kSecDbMeta, mb); !s.ok()) return s;
    ByteReader mrd(mb);
    const uint32_t dim = mrd.u32(), metric = mrd.u32(), n_attrs = mrd.u32();
    const uint64_t lsn = mrd.u64(), n = mrd.u64();
    if (!mrd.done()) return bad("bad db meta section");
    if (dim != cfg.dim) return mismatch("snapshot dim differs from the database settings");
    if (metric != metric_tag()) return mismatch("snapshot metric differs");
    if (n_attrs != cfg.schema.attrs.size() ||
        std::get<std::unique_ptr<MetadataStore>>(mr)->schema().attrs != cfg.schema.attrs)
      return mismatch("snapshot attribute names or their order differ from the settings");
    if (lsn != r.last_lsn()) return bad("db meta lsn differs from snapshot header");
    auto idx = std::move(std::get<std::unique_ptr<HnswIndex>>(ir));
    if (n != idx->size() || r.size(kSecDbIdMap) != n * 8) return bad("snapshot node count differs");
    std::vector<std::byte> ib(r.size(kSecDbIdMap));
    if (Status s = r.read(kSecDbIdMap, ib); !s.ok()) return s;
    std::vector<std::byte> lb(r.size(kSecDbLive));
    if (Status s = r.read(kSecDbLive, lb); !s.ok()) return s;
    const char* lp = reinterpret_cast<const char*>(lb.data());
    auto maybe_lv = read_bitmap_untrusted(lp, lb.size());
    if (!maybe_lv) return bad("bad live bitmap");
    roaring::Roaring lv = std::move(*maybe_lv);
    if (!lv.isEmpty() && lv.maximum() >= n) return bad("live bitmap beyond node count");

    ByteReader idr(ib);
    std::vector<VecId> n2i(static_cast<size_t>(n));
    for (VecId& v : n2i) v = idr.u64();
    std::unordered_map<VecId, NodeId> i2n;
    for (uint32_t node : lv)
      if (!i2n.emplace(n2i[node], node).second) return bad("duplicate live id");

    st.index = std::move(idx);
    st.meta = std::move(std::get<std::unique_ptr<MetadataStore>>(mr));
    st.node_to_id = std::move(n2i);
    st.id_to_node = std::move(i2n);
    st.live = std::move(lv);
    last_lsn = snapshot_lsn = lsn;
    return Status::OK();
  }

  // Replays the WAL after last_lsn into the current state; last_lsn advances to the WAL's end.
  Status Replay() {
    auto apply = [this](const WalRecord& rec) -> Status {
      if (rec.type == RecType::Insert) return st.Insert(rec.id, rec.vec.data(), rec.attrs);
      return st.Remove(rec.id);
    };
    WalReplayResult res;
    Status s = ReplayWal(env, dir, cfg.dim, last_lsn, apply, &res, metric_tag(), schema_tag());
    if (s.ok()) last_lsn = res.last_lsn;
    return s;
  }

  // Newest valid snapshot first, then the previous ones, finally no snapshot (WAL from lsn 1).
  // A snapshot that fails to load is renamed to *.bad so that retention never counts it.
  Status Recover() {
    std::vector<std::string> names;
    if (Status s = env->List(dir, &names); !s.ok()) return s;
    std::vector<std::pair<uint64_t, std::string>> snaps;
    for (const auto& n : names) {
      uint64_t lsn = 0;
      if (ParseSnapName(n, &lsn)) snaps.emplace_back(lsn, n);
    }
    std::sort(snaps.rbegin(), snaps.rend());
    Status last_err;
    for (const auto& [lsn, name] : snaps) {
      Reset();
      const std::string path = dir + "/" + name;
      Status s = LoadSnapshot(path);
      if (!s.ok()) {
        if (s.code() == Status::Code::kInvalidArgument) return s;  // wrong Options: touch nothing
        std::fprintf(stderr, "vecdb: skipping snapshot %s: %s\n", name.c_str(),
                     s.ToString().c_str());
        if (s.code() != Status::Code::kIOError) {
          (void)env->Rename(path, path + ".bad");
          (void)env->SyncDir(dir);
        }
        last_err = s;
        continue;
      }
      s = Replay();
      if (s.ok()) return s;
      std::fprintf(stderr, "vecdb: replay after snapshot %s failed: %s\n", name.c_str(),
                   s.ToString().c_str());
      last_err = s;
    }
    Reset();
    Status s = Replay();
    if (!s.ok() && !snaps.empty()) {
      std::fprintf(stderr, "vecdb: no usable snapshot and WAL not replayable: %s\n",
                   s.ToString().c_str());
    }
    return s;
  }

  // Keep the 2 newest snapshots and every WAL segment that holds a record newer than the OLDER
  // kept snapshot (its fallback). With only one snapshot the fallback is "replay from lsn 1", so
  // every segment stays. Only called after the new snapshot is durable.
  Status Retention() {
    std::vector<std::string> names;
    if (Status s = env->List(dir, &names); !s.ok()) return s;
    std::vector<std::pair<uint64_t, std::string>> snaps, segs;
    for (const auto& n : names) {
      uint64_t lsn = 0;
      if (ParseSnapName(n, &lsn)) snaps.emplace_back(lsn, n);
      if (ParseWalName(n, &lsn)) segs.emplace_back(lsn, n);
    }
    std::sort(snaps.begin(), snaps.end());
    std::sort(segs.begin(), segs.end());
    std::vector<std::string> doomed;
    uint64_t older_lsn = 0;  // lsn of the fallback snapshot (0: none, replay from scratch)
    if (snaps.size() > 2) {
      for (size_t i = 0; i + 2 < snaps.size(); ++i) doomed.push_back(snaps[i].second);
    }
    if (snaps.size() >= 2) older_lsn = snaps[snaps.size() - 2].first;
    // Segment i holds LSNs [first_i, first_{i+1}); it is dead if all of them are <= older_lsn.
    for (size_t i = 0; i + 1 < segs.size(); ++i)
      if (segs[i + 1].first <= older_lsn + 1) doomed.push_back(segs[i].second);
    if (doomed.empty()) return Status::OK();
    Status first_err;
    for (const auto& n : doomed) {
      Status s = env->Remove(dir + "/" + n);
      if (!s.ok() && first_err.ok()) first_err = s;
    }
    Status s = env->SyncDir(dir);
    return first_err.ok() ? s : first_err;
  }

  Status Checkpoint();  // these three need writer_mutex
  Status Compact();
  Status AfterSnapshot();
  void Maintain();

  Status Validate(std::span<const float> v, std::span<const AttrValue> attrs) const {
    if (v.size() != cfg.dim) return Status::InvalidArgument("vector size != dim");
    if (!UsableVector(v)) return Status::InvalidArgument(std::string("vector ") + kBadVector);
    if (attrs.size() > kMaxAttrs) return Status::InvalidArgument("too many attributes");
    for (size_t i = 0; i < attrs.size(); ++i) {
      if (attrs[i].attr >= cfg.schema.attrs.size())
        return Status::InvalidArgument("attribute id out of schema");
      if (i > 0 && attrs[i].attr <= attrs[i - 1].attr)
        return Status::InvalidArgument("attributes must be strictly increasing by id");
    }
    return Status::OK();
  }

  // Appends rec (lsn already set); a failure poisons the DB.
  // more: further records of the same batch follow, so leave the fsync to the last one.
  Status Log(const WalRecord& rec, bool more = false) {
    Status s = wal->Append(rec, more);
    if (!s.ok()) {
      // An I/O failure poisons the writer and the DB; a rejected record (a bug: Validate ran
      // first) does not.
      if (wal->poisoned()) SetPoison(s);
      return s;
    }
    last_lsn = rec.lsn;
    return Status::OK();
  }
};

VecDB::VecDB(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
VecDB::~VecDB() {
  if (impl_) (void)Close();  // clean close is durable; an error here cannot be reported
}

Status VecDB::Close() {
  Impl& d = *impl_;
  std::lock_guard<std::mutex> wl(d.writer_mutex);  // same lock order as Checkpoint
  auto xl = d.WriteLock();
  if (d.closed) return Status::OK();
  d.closed = true;
  Status s = d.GetPoison();  // a poisoned DB has nothing trustworthy left to sync
  if (s.ok() && d.wal) {
    s = d.wal->Sync();
    if (!s.ok()) d.SetPoison(s);
  }
  d.SetPoison(Status::InvalidArgument("VecDB is closed"));  // no-op if already poisoned
  d.wal.reset();
  d.dir_lock.reset();
  return s;
}

Result<std::unique_ptr<VecDB>> VecDB::Open(const Options& opts) {
  if (opts.dir.empty()) return Status::InvalidArgument("dir must not be empty");
  if (opts.dim > kMaxDim) return Status::InvalidArgument("dim must be in 1..65536");
  if (opts.schema.attrs.size() > kMaxAttrs)
    return Status::InvalidArgument("schema has more than kMaxAttrs (16) attributes");
  if (Status s = validate_hnsw_params(opts.hnsw); !s.ok()) return s;
  if (!(opts.compact_at >= 0 && opts.compact_at < 1))
    return Status::InvalidArgument("compact_at must be 0 (off) or a share below 1");
  if (dist_for(opts.metric, detect_simd()) == nullptr)
    return Status::InvalidArgument("unknown metric");

  auto impl = std::make_unique<Impl>();
  impl->dir = opts.dir;
  impl->sync = opts.sync;
  impl->checkpoint_every = opts.checkpoint_every;
  impl->compact_at = opts.compact_at;
  if (opts.env) {
    impl->env = opts.env;
  } else {
    impl->owned_env = NewPosixEnv();
    impl->env = impl->owned_env.get();
  }
  std::error_code ec;
  if (opts.dim == 0) {  // look first, so that a wrong path is reported and not written to
    auto r = read_settings(impl->env, opts.dir);
    if (is_error(r) && std::get<Status>(r).code() == Status::Code::kNotFound)
      return Status::InvalidArgument("no database in " + opts.dir + ": give a dim to create one");
  }
  std::filesystem::create_directories(opts.dir, ec);
  if (ec) return Status::IOError("create_directories " + opts.dir + ": " + ec.message());

  // One VecDB per directory. An Env without LockFile support (NotImplemented) runs unlocked.
  if (Status s = impl->env->LockFile(opts.dir + "/LOCK", &impl->dir_lock);
      !s.ok() && s.code() != Status::Code::kNotImplemented)
    return s;

  auto stored = read_settings(impl->env, opts.dir);
  if (!is_error(stored)) {
    impl->cfg = std::get<Settings>(std::move(stored));
    if (Status s = CheckAgainstStored(opts, impl->cfg, opts.dir); !s.ok()) return s;
  } else {
    const Status& why = std::get<Status>(stored);
    const bool is_new = why.code() == Status::Code::kNotFound;
    if (!is_new && why.code() != Status::Code::kInvalidArgument) return why;
    if (opts.dim == 0) return why;
    if (is_new)
      if (Status s = validate_new_schema(opts.schema); !s.ok()) return s;
    impl->cfg = {opts.dim, opts.metric, opts.hnsw, opts.schema, false};
  }
  impl->dist = dist_for(impl->stored_metric(), detect_simd());
  if (Status s = impl->Recover(); !s.ok()) return s;
  // Before the first WAL segment, so a database never holds a record without its settings. If the
  // file is missing from an older database, recovery has just confirmed what is written here.
  if (impl->env->FileSize(opts.dir + "/" + kSettingsFile) == 0)
    if (Status s = write_settings(impl->env, opts.dir, impl->cfg); !s.ok()) return s;
  const uint64_t next_lsn = impl->last_lsn + 1;

  // Always a NEW segment (never append to an old one).
  auto w = WalWriter::Create(impl->env, opts.dir + "/" + wal_segment_name(next_lsn), impl->cfg.dim,
                             next_lsn, opts.sync, impl->metric_tag(), impl->schema_tag());
  if (is_error(w)) return std::get<Status>(w);
  impl->wal = std::get<std::unique_ptr<WalWriter>>(std::move(w));
  impl->wal_first_lsn = next_lsn;

  return std::unique_ptr<VecDB>(new VecDB(std::move(impl)));
}

Result<Settings> VecDB::ReadSettings(const std::string& dir, Env* env) {
  std::unique_ptr<Env> posix;
  if (env == nullptr) {
    posix = NewPosixEnv();
    env = posix.get();
  }
  return read_settings(env, dir);
}

const Settings& VecDB::settings() const { return impl_->cfg; }

Status VecDB::Insert(VecId id, std::span<const float> vec, std::span<const AttrValue> attrs) {
  Impl& d = *impl_;
  std::lock_guard<std::mutex> wl(d.writer_mutex);
  if (Status p = d.GetPoison(); !p.ok()) return p;
  if (Status s = d.Validate(vec, attrs); !s.ok()) return s;
  if (d.st.id_to_node.count(id)) return Status::AlreadyExists("id already live");

  WalRecord rec;
  rec.type = RecType::Insert;
  rec.lsn = d.last_lsn + 1;
  rec.id = id;
  rec.vec.assign(vec.begin(), vec.end());
  if (d.cfg.normalized) Normalize(&rec.vec);
  rec.attrs.assign(attrs.begin(), attrs.end());
  // WAL append + sync with no state lock held: readers are never stalled by an fsync.
  if (Status s = d.Log(rec); !s.ok()) return s;
  // The record is in the WAL: a failure to apply it is fatal for this process (reopen replays it).
  {
    auto xl = d.WriteLock();
    if (Status s = d.st.Insert(id, rec.vec.data(), attrs); !s.ok()) {
      d.SetPoison(s);
      return s;
    }
  }
  d.Maintain();
  return Status::OK();
}

Status VecDB::InsertBatch(std::span<const InsertItem> items) {
  Impl& d = *impl_;
  std::lock_guard<std::mutex> wl(d.writer_mutex);
  if (Status p = d.GetPoison(); !p.ok()) return p;
  // (1) Check everything first: a batch with a bad item changes nothing.
  std::unordered_set<VecId> ids;
  for (size_t i = 0; i < items.size(); ++i) {
    Status s = d.Validate(items[i].vec, items[i].attrs);
    if (s.ok() && d.st.id_to_node.count(items[i].id))
      s = Status::AlreadyExists("id " + std::to_string(items[i].id) + " already live");
    if (s.ok() && !ids.insert(items[i].id).second)
      s = Status::InvalidArgument("id " + std::to_string(items[i].id) + " is twice in the batch");
    if (!s.ok()) return s.WithContext("item " + std::to_string(i));
  }
  // (2) One log record per item, then a single fsync for all of them.
  std::vector<WalRecord> recs(items.size());
  for (size_t i = 0; i < items.size(); ++i) {
    recs[i] = {RecType::Insert, d.last_lsn + 1, items[i].id, {}, {}};
    recs[i].vec.assign(items[i].vec.begin(), items[i].vec.end());
    if (d.cfg.normalized) Normalize(&recs[i].vec);
    recs[i].attrs.assign(items[i].attrs.begin(), items[i].attrs.end());
    if (Status s = d.Log(recs[i], /*more=*/i + 1 < items.size()); !s.ok()) return s;
  }
  // (3) Apply one by one, so that searches wait for one insert at a time and not for the batch.
  for (const WalRecord& rec : recs) {
    auto xl = d.WriteLock();
    if (Status s = d.st.Insert(rec.id, rec.vec.data(), rec.attrs); !s.ok()) {
      d.SetPoison(s);
      return s;
    }
  }
  d.Maintain();
  return Status::OK();
}

Status VecDB::Remove(VecId id) {
  Impl& d = *impl_;
  std::lock_guard<std::mutex> wl(d.writer_mutex);
  if (Status p = d.GetPoison(); !p.ok()) return p;
  if (!d.st.id_to_node.count(id)) return Status::NotFound("id not live");

  WalRecord rec;
  rec.type = RecType::Delete;
  rec.lsn = d.last_lsn + 1;
  rec.id = id;
  if (Status s = d.Log(rec); !s.ok()) return s;
  {
    auto xl = d.WriteLock();
    if (Status s = d.st.Remove(id); !s.ok()) {
      d.SetPoison(s);
      return s;
    }
  }
  d.Maintain();
  return Status::OK();
}

Result<std::vector<std::pair<VecId, float>>> VecDB::Search(std::span<const float> q, size_t k,
                                                           const FilterExpr& filter,
                                                           Strategy strategy, SearchStats* stats,
                                                           size_t ef) {
  Impl& d = *impl_;
  auto lock = d.ReadLock();
  if (Status p = d.GetPoison(); !p.ok()) return p;
  if (q.size() != d.cfg.dim) return Status::InvalidArgument("query size != dim");
  if (!UsableVector(q)) return Status::InvalidArgument(std::string("query ") + kBadVector);

  std::vector<float> unit;
  if (d.cfg.normalized) {
    unit.assign(q.begin(), q.end());
    Normalize(&unit);
    q = unit;
  }

  std::vector<std::pair<VecId, float>> out;
  if (d.st.live.isEmpty() || k == 0) return out;  // everything is a tombstone: nothing to return
  auto emit = [&](const std::vector<Neighbor>& nbs) {
    out.reserve(nbs.size());
    for (const Neighbor& nb : nbs) out.emplace_back(d.st.node_to_id[nb.id], nb.dist);
  };
  ef = std::max(k, ef == 0 ? kDefaultEf : ef);
  // Explicit strategies are honoured; Auto goes through the planner (exact |S|/n, mean degree).
  if (std::holds_alternative<True>(filter)) {
    if (stats) stats->passing = d.st.live.cardinality();
    emit(search_filtered(strategy, *d.st.index, q.data(), k, ef, d.st.live, stats));
  } else {
    const roaring::Roaring allowed =
        d.st.meta->eval(filter, d.st.live);  // already restricted to live
    if (stats) stats->passing = allowed.cardinality();
    emit(search_filtered(strategy, *d.st.index, q.data(), k, ef, allowed, stats));
  }
  return out;
}

Result<std::vector<float>> VecDB::GetVector(VecId id) const {
  const Impl& d = *impl_;
  auto lock = d.ReadLock();
  if (Status p = d.GetPoison(); !p.ok()) return p;
  const auto it = d.st.id_to_node.find(id);
  if (it == d.st.id_to_node.end()) return Status::NotFound("id not live");
  const float* v = d.st.index->vector(it->second);
  return std::vector<float>(v, v + d.cfg.dim);
}

DbStats VecDB::stats() const {
  const Impl& d = *impl_;
  auto lock = d.ReadLock();
  DbStats st;
  st.nodes = d.st.node_to_id.size();
  st.live = d.st.live.cardinality();
  st.tombstones = st.nodes - st.live;
  st.log_records = d.last_lsn - d.snapshot_lsn;
  st.maintenance = d.maintenance;
  st.tombstone_ratio =
      st.nodes ? static_cast<double>(st.tombstones) / static_cast<double>(st.nodes) : 0.0;
  return st;
}

// After a write, with writer_mutex held. The write itself is done and acknowledged whatever happens
// here; a failure is kept for stats(), and one that poisons is reported by the next call.
void VecDB::Impl::Maintain() {
  if (last_lsn < retry_lsn) return;
  const uint64_t nodes = st.node_to_id.size(), dead = nodes - st.live.cardinality();
  Status s;
  if (compact_at > 0 && dead >= 1000 &&
      static_cast<double>(dead) >= compact_at * static_cast<double>(nodes)) {
    s = Compact();
  } else if (checkpoint_every > 0 && last_lsn - snapshot_lsn >= checkpoint_every &&
             last_lsn - snapshot_lsn >= nodes / 4) {
    s = Checkpoint();
  } else {
    return;
  }
  if (!s.ok()) retry_lsn = last_lsn + std::max<uint64_t>(checkpoint_every, 1000);
  auto xl = WriteLock();
  maintenance = s;
}

// Checkpoint and Compact hold writer_mutex, so nothing changes `st` while they read it: searches go
// on, writes wait.
Status VecDB::Checkpoint() {
  std::lock_guard<std::mutex> wl(impl_->writer_mutex);
  return impl_->Checkpoint();
}

Status VecDB::Compact() {
  std::lock_guard<std::mutex> wl(impl_->writer_mutex);
  return impl_->Compact();
}

Status VecDB::Impl::Checkpoint() {
  if (Status p = GetPoison(); !p.ok()) return p;
  // (1) Every record the snapshot covers must be in a WAL file first (matters under EveryN/None).
  //     A failed fsync is never retried: the DB is poisoned.
  if (Status s = wal->Sync(); !s.ok()) {
    SetPoison(s);
    return s;
  }
  // (2) Snapshot. A failure here leaves the WAL untouched and still valid: the DB stays usable.
  if (Status s = WriteSnapshot(st); !s.ok()) return s;
  return AfterSnapshot();
}

// The rest of a checkpoint or compaction, once the new snapshot is durable.
Status VecDB::Impl::AfterSnapshot() {
  snapshot_lsn = last_lsn;
  // (3) New segment at last_lsn + 1 (Create: header Sync, SyncDir). Skipped if the open segment
  //     has no records yet (same file name). A failure leaves the WAL state uncertain: poison.
  if (wal_first_lsn != last_lsn + 1) {
    auto w = WalWriter::Create(env, dir + "/" + wal_segment_name(last_lsn + 1), cfg.dim,
                               last_lsn + 1, sync, metric_tag(), schema_tag());
    if (is_error(w)) {
      SetPoison(std::get<Status>(w));
      return GetPoison();
    }
    wal = std::get<std::unique_ptr<WalWriter>>(std::move(w));
    wal_first_lsn = last_lsn + 1;
  }
  // (4) Only now, with the new snapshot durable, delete what the fallback no longer needs. A
  //     failure only leaves extra files behind.
  return Retention();
}

// Rebuilds the index and metadata from live nodes only (old NodeId order, so the result is
// deterministic) with new dense NodeIds. The new snapshot (rename + SyncDir) is the commit point: a
// crash before it recovers the old snapshot + WAL, a crash after it recovers the compacted one.
// Attributes never set on a node stay unset, so no filter changes its result.
Status VecDB::Impl::Compact() {
  if (Status p = GetPoison(); !p.ok()) return p;
  // (1) Same as Checkpoint: every acked record must be in a WAL file before the snapshot.
  if (Status s = wal->Sync(); !s.ok()) {
    SetPoison(s);
    return s;
  }
  // (2) Build the new state off to the side, while searches use the old one.
  State fresh = Empty(std::max<size_t>(1024, static_cast<size_t>(st.live.cardinality())));
  std::vector<AttrValue> attrs;
  for (uint32_t old : st.live) {  // ascending NodeId
    attrs.clear();
    for (size_t i = 0; i < cfg.schema.attrs.size(); ++i)
      if (const auto a = static_cast<AttrId>(i); st.meta->has(old, a))
        attrs.push_back({a, st.meta->get(old, a)});
    if (Status s = fresh.Insert(st.node_to_id[old], st.index->vector(old), attrs); !s.ok())
      return s;
  }
  // (3) Commit point. A failure changes nothing: the old state and the WAL are untouched.
  if (Status s = WriteSnapshot(fresh); !s.ok()) return s;
  {  // (4) The only moment searches wait: exchanging pointers.
    auto xl = WriteLock();
    std::swap(st, fresh);
  }  // the old state is freed after the lock, when `fresh` goes out of scope
  return AfterSnapshot();
}

}  // namespace vecdb
