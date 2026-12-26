# ARCHITECTURE (frozen design — change only via an ADR)

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

Sections in this file (grep for them, don't read all): `Key interfaces`, `// core/types.h`, `// distance/distance.h`, `// index/hnsw.h`, `// meta/filter.h`, `// storage/env.h`, `// storage/snapshot.h`, `// storage/wal.h`, `// query/planner.h`, `// db/db.h`, `Write ordering and lock order`, `WAL on-disk format`, `Reader rule`, `Snapshot on-disk format`, `Repo structure`, `CMake presets`.

```text
Seven modules, layered so that the index knows nothing about files and storage knows
nothing about graphs. Only db/ sees everything.

 Module          Owns                                                          Depends on

 core/            Status , ids, aligned allocation, RNG, CRC32C                —

 distance/       Scalar, AVX2, (NEON) kernels for L2, dot and                  core
                 cosine; runtime dispatch

 index/           HnswIndex , BruteForce , visited-list pool, search           core, distance
                 stats

 Module        Owns                                                Depends on

  meta/        Schema, columns, inverted Roaring bitmaps, filter   core, CRoaring
               AST + evaluator

  storage/     Env , PosixEnv , RecordingEnv ,                     core
               FaultInjectionEnv , WAL writer/reader, snapshot
               writer/reader

  query/       Four strategies, Planner , cost model               index, meta

  db/          VecDB facade: open/recover, insert, remove,         everything
               search, checkpoint, compact, locking

Writes go right first (log and fsync in storage/ ), then down into memory ( index/ +
 meta/ ). Searches go left through the planner in query/ . Recovery runs the storage path
in reverse. The index never does file I/O.

Key interfaces (signatures only)

 // core/types.h
 using VecId = uint64_t;    // external id, user-chosen
 using NodeId = uint32_t;   // internal dense id = row in every array
 struct Neighbor { NodeId id; float dist; };
 class Status { /* ok(), code(), message(); static Status Corruption(...),
                   IOError(...), AlreadyExists(...), NotFound(...) */ };
 template <class T> using Result = std::variant<T, Status>; // or a tiny
 Expected<T>

 // distance/distance.h
 using DistFn = float (*)(const float* a, const float* b, size_t dim);
 enum class Metric { L2, InnerProduct, Cosine };
 enum class SimdLevel { Scalar, AVX2, NEON };
 SimdLevel detect_simd();   // __builtin_cpu_supports("avx2") &&
 __builtin_cpu_supports("fma")
 DistFn l2_sq(SimdLevel);   // squared L2 for ranking; Euclidean distance =
 sqrt(l2_sq)
 DistFn neg_dot(SimdLevel);
 DistFn cosine(SimdLevel); // 1 - dot(a,b) / (||a|| * ||b||); explicit kernel
 for VectorForge FR2

 // index/hnsw.h
 struct SearchStats { uint64_t dist_comps = 0, hops = 0, visited = 0; bool

budget_hit = false; };
enum class FilterMode { Strict, Permissive };
struct HnswParams { uint32_t M = 16, M0 = 32, ef_construction = 200; uint64_t
seed = 42; };
// level(node) = floor(-ln(u) * mL), mL = 1/ln(M), x = splitmix64(seed ^
node),
// u = ((x >> 11) + 1) * 0x1p-53, so u is in (0, 1] and ln(0) never happens.
// Stateless: live builds, WAL replay and snapshot + WAL replay give every
node the same level.

class HnswIndex {
 public:
   HnswIndex(uint32_t dim, HnswParams p, DistFn dist, size_t capacity);
   NodeId insert(const float* v);                       // single writer
   template <class Pred>                                // Pred: bool
operator()(NodeId) const
   std::vector<Neighbor> search(const float* q, size_t k, size_t ef,
                                const Pred& pass, FilterMode mode,
                                SearchStats* st = nullptr,
                                uint64_t max_dist_comps = UINT64_MAX) const;
   // st->budget_hit = true if the budget stopped the search early
   const float* vector(NodeId) const;
   size_t size() const;
   // graph access for snapshot, diagnostics and compaction
   std::span<const NodeId> neighbors(NodeId, int level) const;
   int level(NodeId) const; NodeId entry_point() const; int max_level()
const;
   void save(SectionWriter&) const;                     // the index owns its
section layout
   // unique_ptr: load() can report a corrupt snapshot without exceptions, and
   // HnswIndex need not be movable (its visited pool may hold a std::mutex)
   static Result<std::unique_ptr<HnswIndex>> load(SectionReader&); //
storage/ only sees opaque sections
};

// meta/filter.h
struct Eq { AttrId a; uint32_t v; };   struct In { AttrId a;
std::vector<uint32_t> vs; };
struct Range { AttrId a; uint32_t lo, hi; };                  // time buckets
struct And; struct Or; struct Not;
using FilterExpr = std::variant<Eq, In, Range, std::shared_ptr<const And>,
                                std::shared_ptr<const Or>,
std::shared_ptr<const Not>>;

                                // copyable; a tiny AST built once per query

class MetadataStore {
 public:
   explicit MetadataStore(Schema);
   void put(NodeId, std::span<const AttrValue>);
   uint32_t get(NodeId, AttrId) const;                  // column read, for
post-filter
   roaring::Roaring eval(const FilterExpr&, const roaring::Roaring& live)
const;
   void save(SectionWriter&) const;
   // same reason as HnswIndex::load: report corruption without exceptions
   static Result<std::unique_ptr<MetadataStore>> load(SectionReader&);
};

// storage/env.h (LevelDB-style; every file op goes through this)
class WritableFile { public: virtual Status Append(std::span<const
std::byte>) = 0;
                     virtual Status Sync() = 0; virtual Status Close() = 0;
                     virtual ~WritableFile(); };
class SequentialFile { public:
  virtual Status Read(std::span<std::byte> dst, size_t* n) = 0; // loops
until dst is full or EOF
  virtual ~SequentialFile(); };
class Env { public:
  virtual Status NewWritableFile(const std::string&,
std::unique_ptr<WritableFile>*) = 0;
  virtual Status NewAppendableFile(const std::string&,
std::unique_ptr<WritableFile>*) = 0;
  virtual Status NewSequentialFile(const std::string&,
std::unique_ptr<SequentialFile>*) = 0;
  virtual uint64_t FileSize(const std::string&) = 0;
  virtual Status Rename(const std::string& from, const std::string& to) = 0;
  virtual Status SyncDir(const std::string& dir) = 0;
  virtual Status Truncate(const std::string&, uint64_t size) = 0;
  virtual Status List(const std::string& dir, std::vector<std::string>*) = 0;
  virtual Status Remove(const std::string&) = 0; };
class RecordingEnv : public Env { /* wraps PosixEnv, logs every call; tests
assert the order */ };
class FaultInjectionEnv : public Env { /* append-only model: per file, synced
length;
   SimulatePowerLoss() keeps synced bytes + a random contiguous prefix of the
rest,

   reverts creates/renames whose directory was never synced; can fail a
chosen Sync() */ };

// storage/snapshot.h: generic sections, knows nothing about graphs or
bitmaps
class SectionWriter { public: void add(uint32_t id, std::span<const
std::byte>);
                      Status commit(Env*, const std::string& dir, uint64_t
last_lsn); };
class SectionReader { public: static Result<SectionReader> open(Env*, const
std::string& path);
                      uint64_t size(uint32_t id) const;
// verifies CRCs on open
                      Status read(uint32_t id, std::span<std::byte> dst); };
// straight into aligned memory

// storage/wal.h
enum class SyncPolicy { EveryRecord, EveryN, None };
enum class RecType : uint8_t { Insert = 1, Delete = 2 };   // checkpoints
rotate segments; no record
struct WalRecord { RecType type; uint64_t lsn; VecId id; std::vector<float>
vec;
                   std::vector<AttrValue> attrs; };
class WalWriter { public: Status Append(const WalRecord&); Status Sync();
uint64_t last_lsn() const; };
enum class TailState { Clean, TornTail, Corruption };
class WalReader { public: std::optional<WalRecord> Next(); TailState state()
const;
                  uint64_t valid_bytes() const; };

// query/planner.h
enum class Strategy { Pre, Post, TraverseStrict, TraversePermissive, Auto };
struct QueryPlan { Strategy s; size_t ef; size_t oversample; double
est_cost_dc; };
class Planner { public:
  QueryPlan choose(size_t n_pass, size_t n_total, size_t k, double
recall_target) const;
  QueryPlan choose_v2(const float* q, const roaring::Roaring& pass, /*...*/)
const; };

// db/db.h
struct Options { std::string dir; uint32_t dim; Schema schema; HnswParams
hnsw;

                   Metric metric = Metric::L2;
                   SyncPolicy sync = SyncPolicy::EveryRecord; Env* env =
 nullptr; };
 class VecDB { public:
    static Result<std::unique_ptr<VecDB>> Open(const Options&);        //
 recovers
    Status Insert(VecId, std::span<const float>, std::span<const AttrValue>);
    Status Remove(VecId);                                              //
 NotFound if unknown or deleted
    Result<std::vector<std::pair<VecId,float>>> Search(std::span<const float>
 q, size_t k,
                                                       const FilterExpr&,
                                                       Strategy =
 Strategy::Auto,
                                                       SearchStats* = nullptr);
    Status Checkpoint();   // snapshot + WAL rotation
    Status Compact();      // rebuild without tombstones
    // Poisoned state: any WAL Append or Sync error, or a failure applying an
 already-synced
    // record, poisons the DB. Every later call returns that error until
 reopen. A failed fsync
    // is never retried. On reopen, recovery truncates the torn tail or replays
 the synced record.
 };

Write ordering and lock order
Insert: take writer_mutex → if the VecId is already live, return AlreadyExists (no
implicit upsert; a deleted id may be re-inserted and gets a new NodeId) → append the
WAL record → Sync() per policy (any Append or Sync error poisons the DB until reopen;
never retry a failed fsync) → take shared_mutex exclusively and apply to metadata and
index → release shared_mutex → release writer_mutex → return OK. The ack means
“logged”, so recovery can always rebuild what was acked.

Remove follows the same path: an unknown or already-deleted VecId returns NotFound
before anything is logged.

Lock-order rule: always acquire writer_mutex → shared_mutex , never the reverse.
 Search takes shared_mutex shared. Checkpoint() and Compact() take writer_mutex
first, then shared_mutex exclusively. This guarantees that they never run alongside a
WAL append or rotation, and never write a snapshot whose last_lsn includes a record
that is not yet applied in memory.

WAL on-disk format ( wal-<first_lsn:020>.log )
All integers little-endian. One segment file per checkpoint interval.

 Part            Field             Size                    Notes

 File header     magic             8B
                 VDBWAL01

                 version           u16                     =3 (=2 before ADR 0014, =1 before ADR 0013)

                 metric            u16                     0 L2, 1 IP, 2 cosine

                 dim               u32                     must match Options::dim

                 first_lsn         u64                     LSN of the first record in this
                                                           segment

                 schema_crc        u32                     CRC32C of the attribute names (version 3)

                 header_crc        u32                     CRC32C of the bytes above

 Record          payload_len       u32                     bytes after this 9-byte header
 header

                 crc               u32                     CRC32C over payload_len + type
                                                           + payload

                 type              u8                      1 Insert, 2 Delete

 Insert          lsn               u64                     strictly increasing by 1
 payload

                 id                u64                     external VecId

                 vector            dim × f32               raw floats

                 n_attrs           u16

                 attrs             n × (u16 attr_id, u32
                                   value)

 Delete          lsn, id           u64, u64
 payload

A new segment (including the first WAL of a new DB) is created → its header is written
and Synced → SyncDir → only then are records in it acked.

Reader rule, in this order:

 1. Fewer than 9 bytes left → torn tail.

 2. payload_len > MAX_RECORD_BYTES (8 + 8 + dim×4 + 2 + kMaxAttrs×6; kMaxAttrs = 16 is a
   format constant, see docs/wal_format.md) → corruption, unless fewer than 9 + MAX_RECORD_BYTES bytes
   remain from this header to EOF. Without this check, one flipped bit in a length field
    makes record 5 of 1,000 look like it runs past EOF, and the reader would truncate 995
    good records as a “torn tail”.
 3. A short payload or bad CRC is a torn tail only if it is the last thing in the file: the record
    reaches EOF, or every byte after it is zero (a file extended but not yet written).
 4. A bad record with any non-zero bytes after it → corruption: refuse to open and report
    the offset. Never silently skip or drop a record in the middle.

Before accepting any torn tail (rules 1–3), scan the remaining bytes for a record with a
valid CRC and an LSN above the last good one; if one exists → corruption. The scan covers
at most about one record, so it is cheap. A torn tail is allowed only in the newest segment:
a bad ending in any older segment is corruption, and LSNs must continue without gaps
across segments. An accepted torn tail is truncated to valid_bytes ; with EveryRecord
this can only drop an un-acked record, because every acked record was fully synced.

Snapshot on-disk format ( snap-<last_lsn:020>.bin )
Each component serializes its own sections ( HnswIndex::save , MetadataStore::save ,
the id map and tombstones in db/ ); db/ coordinates the checkpoint and storage/ just
writes numbered, checksummed sections. Written as snap.tmp → fsync → rename →
fsync(dir) while holding writer_mutex and then shared_mutex exclusively. Loaded
section by section with a read loop in SequentialFile::Read (repeat until the buffer is
full or EOF) straight into 64-byte-aligned heap buffers that the index owns and can grow,
so there is no whole-file copy and Insert() after Open() needs no special case. No
 mmap : a read-only mapping can’t be appended to.

 Section          Contents

 Header (4 KB)    magic VDBSNAP1 , version, dim, n_nodes, M, M0,
                  ef_construction, seed, max_level, entry_point,
                  last_lsn, section table (offset, length, crc32c) × 8,
                  header_crc

 Vectors          n × dim × f32, contiguous

 Id map           n × u64 (NodeId → VecId)

 Levels           n × u8

 Section         Contents

 Level-0 graph   n × (u32 count + M0 × u32), fixed stride, unused
                 slots zero

 Upper graph     CSR: offsets (u64) + neighbor ids (u32) for nodes
                 with level ≥ 1

 Tombstones      Roaring portable serialization

 Metadata        per attribute: column (n × u32), then for each value:
                 (u32 value, u32 bytes, Roaring portable bytes)

 Footer          magic VDBEND01 + whole-file crc32c

Two invariants worth testing: save(load(f)) == f byte for byte, and a snapshot never
references an LSN that isn’t fully covered by WAL segments on disk. WAL retention: keep
the newest two valid snapshots and every segment with records newer than the older
one, because that older snapshot is the fallback. Delete only what is older than it.

Repo structure

vecdb/
├── CMakeLists.txt CMakePresets.json .clang-format .gitignore LICENSE (MIT)
├── README.md CHANGELOG.md CONTRIBUTING.md Dockerfile
├── cmake/          Dependencies.cmake (CRoaring via FetchContent) Sanitizers.cmake Warnings.cmake
├── include/vecdb/  db.h status.h version.h c_api.h              # public API only
├── src/
│   ├── core/       types.h aligned.h bytes.h rng.h status.cc version.cc
│   ├── distance/   distance.h scalar.cc avx2.{h,cc} neon.{h,cc}  # runtime dispatch (detect_simd)
│   ├── index/      hnsw.{h,cc} brute_force.h visited_pool.h search_stats.h graph_stats.{h,cc}
│   ├── meta/       schema.h filter.h filter_eval.cc filter_parse.{h,cc} metadata_store.{h,cc}
│   ├── storage/    env.h posix_env.* recording_env.* fault_env.* crc32c.* wal.h wal_writer.cc
│   │               wal_reader.cc snapshot.{h,cc} section_ids.h
│   ├── query/      strategies.{h,cc} planner.{h,cc} local_probe.{h,cc}
│   ├── db/         db.cc (open/recover, insert, remove, search, checkpoint, compact) c_api.cc
│   ├── eval/       recall.h filters.h
│   └── io/         vecs.h
├── tools/          vecdb_cli.cc (binary: vecdb) bench_filtered.cc graph_diag.cc gate1.cc gate2.cc
│                   crash_harness.cc powerloss_loop.cc powerloss_lib.h bench_threads.cc
│                   bench_sync.cc fuzz_wal_reader.cc paper_search.cc
├── tests/unit/     test_hnsw.cc test_wal_*.cc test_snapshot*.cc test_checkpoint.cc test_db*.cc
│                   test_planner.cc test_concurrency.cc test_compaction.cc test_powerloss.cc ...
├── bench/micro/    bm_distance.cc bm_bitmap.cc bm_hnsw.cc bm_wal.cc bm_smoke.cc  # Google Benchmark
├── python/         vecdb.py (ctypes over c_api.h) test_vecdb.py
├── scripts/        data: fetch_sift.sh make_derived.sh gen_attrs.py ground_truth.py kmeans.py
│                   benchmarks: final_bench.sh sweep_day09.sh sweep_day13.sh param_sweep.sh
│                   bench_scaling.sh aggregate_results.py hnswlib_ref.py brute_ref.py
│                   durability: crash_loop.sh   verification: check.sh reproduce.sh check_repro.py
│                   arxiv/ (select_subset.py embed.py gt.py ask.py)
├── results/        day13/ final/<date>/ param_sweep/ scaling/ reference/   # committed
├── data/           (gitignored; SIFT, derived attributes and ground truth)
├── docs/           wal_format.md snapshot_format.md DESIGN.md DURABILITY.md METHODOLOGY.md
│   │               GATES.md FR_TABLE.md INTERVIEW_PREP.md DEMO_VIDEO.md data.md ...
│   └── adr/        0001-local-first-development.md ... 0012-metrics-and-cosine-storage.md (README.md = index)
└── .github/workflows/ci.yml

CMake presets: debug , release ( -O3 -g -fno-omit-frame-pointer ), asan
(ASan+UBSan), tsan , bench (release + LTO). Put the AVX2 file in its own target with -
mavx2 -mfma so the rest of the binary stays portable; don’t use -march=native globally.
Build roaring.c as its own C library target without -Werror , and expose its headers
with target_include_directories(roaring SYSTEM PUBLIC ...) so third-party
warnings can’t break your build.
```
