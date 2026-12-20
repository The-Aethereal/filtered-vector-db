// VecDB v0 (Day 7): WAL-then-apply, replay on Open, poison on I/O failure.
// Concurrency: one std::mutex serializes Insert, Remove and Search (Day 13 adds the shared_mutex).
// Strategy is ignored: every search is "traverse permissive" with a live-and-filter predicate
// (Day 8 adds the real strategies). No snapshots yet: Checkpoint and Compact are NotImplemented.
#include "vecdb/db.h"

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <system_error>
#include <unordered_map>

#include "meta/metadata_store.h"
#include "roaring/roaring.hh"
#include "storage/posix_env.h"

namespace vecdb {

struct VecDB::Impl {
  Options opts;
  std::unique_ptr<Env> owned_env;
  Env* env = nullptr;
  std::unique_ptr<HnswIndex> index;
  std::unique_ptr<MetadataStore> meta;
  std::unique_ptr<WalWriter> wal;
  std::unordered_map<VecId, NodeId> id_to_node;  // live ids only
  std::vector<VecId> node_to_id;                 // every node, live or tombstone
  roaring::Roaring live;                         // live NodeIds
  uint64_t last_lsn = 0;
  Status poison;  // ok until the first WAL failure
  std::mutex mu;

  // Shared by Insert and WAL replay: the in-memory effect of an Insert record.
  Status ApplyInsert(VecId id, const float* vec, std::span<const AttrValue> attrs) {
    if (id_to_node.count(id)) return Status::AlreadyExists("id already live");
    const NodeId n = index->insert(vec);
    if (n != node_to_id.size()) return Status::Corruption("node id out of sync with id map");
    meta->put(n, attrs);
    node_to_id.push_back(id);
    id_to_node.emplace(id, n);
    live.add(n);
    return Status::OK();
  }
  // Shared by Remove and WAL replay: the in-memory effect of a Delete record.
  Status ApplyRemove(VecId id) {
    auto it = id_to_node.find(id);
    if (it == id_to_node.end()) return Status::NotFound("id not live");
    live.remove(it->second);
    id_to_node.erase(it);
    return Status::OK();
  }

  Status Validate(std::span<const float> v, std::span<const AttrValue> attrs) const {
    if (v.size() != opts.dim) return Status::InvalidArgument("vector size != dim");
    if (attrs.size() > kMaxAttrs) return Status::InvalidArgument("too many attributes");
    for (size_t i = 0; i < attrs.size(); ++i) {
      if (attrs[i].attr >= opts.schema.attrs.size())
        return Status::InvalidArgument("attribute id out of schema");
      if (i > 0 && attrs[i].attr <= attrs[i - 1].attr)
        return Status::InvalidArgument("attributes must be strictly increasing by id");
    }
    return Status::OK();
  }

  // Appends rec (lsn already set); a failure poisons the DB.
  Status Log(const WalRecord& rec) {
    Status s = wal->Append(rec);
    if (!s.ok()) {
      // An I/O failure poisons the writer and the DB; a rejected record (a bug: Validate ran
      // first) does not.
      if (wal->poisoned()) poison = s;
      return s;
    }
    last_lsn = rec.lsn;
    return Status::OK();
  }
};

VecDB::VecDB(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
VecDB::~VecDB() = default;

Result<std::unique_ptr<VecDB>> VecDB::Open(const Options& opts) {
  if (opts.dim == 0) return Status::InvalidArgument("dim must be > 0");
  if (opts.dir.empty()) return Status::InvalidArgument("dir must not be empty");
  DistFn dist = nullptr;
  if (opts.metric == Metric::L2) {
    dist = l2_sq(detect_simd());
  } else if (opts.metric == Metric::InnerProduct) {
    dist = neg_dot(detect_simd());
  } else {
    return Status::NotImplemented("cosine metric");
  }

  auto impl = std::make_unique<Impl>();
  impl->opts = opts;
  if (opts.env) {
    impl->env = opts.env;
  } else {
    impl->owned_env = NewPosixEnv();
    impl->env = impl->owned_env.get();
  }
  std::error_code ec;
  std::filesystem::create_directories(opts.dir, ec);
  if (ec) return Status::IOError("create_directories " + opts.dir + ": " + ec.message());

  impl->index = std::make_unique<HnswIndex>(opts.dim, opts.hnsw, dist, 1024);
  impl->meta = std::make_unique<MetadataStore>(opts.schema);

  Impl* d = impl.get();
  auto apply = [d](const WalRecord& r) -> Status {
    if (r.type == RecType::Insert) return d->ApplyInsert(r.id, r.vec.data(), r.attrs);
    return d->ApplyRemove(r.id);
  };
  WalReplayResult res;
  Status s = ReplayWal(impl->env, opts.dir, opts.dim, /*after_lsn=*/0, apply, &res);
  if (!s.ok()) return s;
  impl->last_lsn = res.last_lsn;

  // Always a NEW segment (never append to an old one).
  auto w = WalWriter::Create(impl->env, opts.dir + "/" + wal_segment_name(res.last_lsn + 1),
                             opts.dim, res.last_lsn + 1, opts.sync);
  if (is_error(w)) return std::get<Status>(w);
  impl->wal = std::get<std::unique_ptr<WalWriter>>(std::move(w));

  return std::unique_ptr<VecDB>(new VecDB(std::move(impl)));
}

Status VecDB::Insert(VecId id, std::span<const float> vec, std::span<const AttrValue> attrs) {
  Impl& d = *impl_;
  std::lock_guard<std::mutex> lock(d.mu);
  if (!d.poison.ok()) return d.poison;
  if (Status s = d.Validate(vec, attrs); !s.ok()) return s;
  if (d.id_to_node.count(id)) return Status::AlreadyExists("id already live");

  WalRecord rec;
  rec.type = RecType::Insert;
  rec.lsn = d.last_lsn + 1;
  rec.id = id;
  rec.vec.assign(vec.begin(), vec.end());
  rec.attrs.assign(attrs.begin(), attrs.end());
  if (Status s = d.Log(rec); !s.ok()) return s;
  // The record is in the WAL: a failure to apply it is fatal for this process (reopen replays it).
  if (Status s = d.ApplyInsert(id, vec.data(), attrs); !s.ok()) {
    d.poison = s;
    return s;
  }
  return Status::OK();
}

Status VecDB::Remove(VecId id) {
  Impl& d = *impl_;
  std::lock_guard<std::mutex> lock(d.mu);
  if (!d.poison.ok()) return d.poison;
  if (!d.id_to_node.count(id)) return Status::NotFound("id not live");

  WalRecord rec;
  rec.type = RecType::Delete;
  rec.lsn = d.last_lsn + 1;
  rec.id = id;
  if (Status s = d.Log(rec); !s.ok()) return s;
  if (Status s = d.ApplyRemove(id); !s.ok()) {
    d.poison = s;
    return s;
  }
  return Status::OK();
}

Result<std::vector<std::pair<VecId, float>>> VecDB::Search(std::span<const float> q, size_t k,
                                                           const FilterExpr& filter, Strategy,
                                                           SearchStats* stats) {
  Impl& d = *impl_;
  std::lock_guard<std::mutex> lock(d.mu);
  if (!d.poison.ok()) return d.poison;
  if (q.size() != d.opts.dim) return Status::InvalidArgument("query size != dim");

  std::vector<std::pair<VecId, float>> out;
  auto emit = [&](const std::vector<Neighbor>& nbs) {
    out.reserve(nbs.size());
    for (const Neighbor& nb : nbs) out.emplace_back(d.node_to_id[nb.id], nb.dist);
  };
  const size_t ef = std::max<size_t>(k, 100);
  if (std::holds_alternative<True>(filter)) {
    auto pass = [&](NodeId n) { return d.live.contains(n); };
    emit(d.index->search(q.data(), k, ef, pass, FilterMode::Permissive, stats));
  } else {
    const roaring::Roaring allowed = d.meta->eval(filter, d.live);  // already restricted to live
    auto pass = [&](NodeId n) { return allowed.contains(n); };
    emit(d.index->search(q.data(), k, ef, pass, FilterMode::Permissive, stats));
  }
  return out;
}

Status VecDB::Checkpoint() { return Status::NotImplemented("VecDB::Checkpoint (Day 8/9)"); }
Status VecDB::Compact() { return Status::NotImplemented("VecDB::Compact (Day 8/9)"); }

}  // namespace vecdb
