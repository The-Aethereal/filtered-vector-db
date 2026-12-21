# filtered-vector-db

A filtered vector database in C++20, built from scratch (HNSW + Roaring-bitmap filters + WAL and
snapshots) to measure **when each filtering strategy wins**, and a query planner that picks the
right one per query.

> Demo video: <!-- TODO (Day 19): public demo-video link -->

Team entry for ACM VectorForge (deadline 20 Jan 2027). MIT licence.

## The chart

![QPS at recall >= 0.95 vs filter selectivity, SIFT1M](results/final/2026-12-20/qps_vs_selectivity_sift1m_r0.95.png)

*SIFT1M, 1,000 queries, k = 10, best QPS at recall@10 ≥ 0.95 over ef ∈ {16…512}, median of 3 runs,
one pinned core. Left to right: independent, correlated and anti-correlated filters.*

No single strategy wins: **pre-filtering** (scan the matching vectors) wins below ~1 % selectivity,
**graph search with post-filtering** wins once most vectors match, and in between the answer depends
on whether the filter is correlated with the query (strict in-graph search stays fast, e.g. 5,860
QPS at 10 % on SIFT1M, 44× pre-filtering) or anti-correlated (nothing passes near the query; every
method degrades to scan speed). The **planner (`auto`)** probes the query's graph neighbourhood
with zero extra distance computations and lands within 0.75–0.98 of the best fixed strategy on
SIFT1M in all 15 cases, up to **152× faster than brute force**.

## Quickstart

```bash
git clone https://github.com/The-Aethereal/filtered-vector-db && cd filtered-vector-db
cmake --preset release && cmake --build --preset release
scripts/fetch_sift.sh                      # SIFT1M (TEXMEX) into $DATA_DIR/sift (default ~/data), links ./data
pip install -r scripts/requirements.txt    # numpy, matplotlib (+ hnswlib, referee only)
scripts/make_derived.sh sift100k           # attributes, k-means clusters, exact filtered ground truth
build/release/bench_filtered --dataset sift100k --strategy auto --regime indep,corr,anti --t 1,10,100,1000
```

Run inside your Linux/WSL home directory (not `/mnt/c`). Verification loop:
`scripts/check.sh [debug|asan|tsan|release]`. Data pipeline: `scripts/README_data.md`.

CLI (`build/release/vecdb`):

```bash
vecdb load-fvecs --dir /tmp/db --file data/sift/sift_base.fvecs --limit 100000 \
                 --attrs data/derived/sift100k/attrs.ivecs --attr-names sel,category,day,cluster
vecdb search --dir /tmp/db --query-file data/sift/sift_query.fvecs --row 0 --k 10 \
             --filter "category = 3 AND day BETWEEN 0 AND 89" --strategy auto
vecdb delete --dir /tmp/db --id 42 && vecdb checkpoint --dir /tmp/db
```

Python: `python/vecdb.py` (ctypes over the C API in `include/vecdb/c_api.h`, see `docs/python.md`).

## VectorForge requirements (FR1–FR10)

See [docs/FR_TABLE.md](docs/FR_TABLE.md) for the mapping of every requirement to source files,
tests and evidence. No FAISS, hnswlib, Annoy, Milvus, ChromaDB or Pinecone in the engine; hnswlib
appears only as an external referee (`scripts/hnswlib_ref.py`).

## Architecture

```
include/vecdb/   public API (db.h, status.h, c_api.h)
src/core/        types, Status/Result, byte-order helpers, aligned buffers
src/distance/    L2 / dot / cosine: scalar, AVX2+FMA, NEON; runtime dispatch (VECDB_SIMD=scalar)
src/index/       HnswIndex (heuristic neighbour selection, prefetch), BruteForce, graph stats
src/meta/        schema, columns, Roaring bitmaps, filter AST + evaluator + parser
src/storage/     Env (Posix / Recording / FaultInjection), CRC32C, WAL, snapshots
src/query/       pre / post / strict / permissive strategies, planner v2 + zero-DC local probe
src/db/          VecDB: open/recover, insert, remove, search, checkpoint, compact
```

- **Write path:** writer mutex → validate → WAL append + fsync (per `SyncPolicy`) → apply under the
  exclusive state lock → ack. Readers take a shared lock; waiting writers get priority.
- **Recovery:** newest valid snapshot (fall back to the previous one if corrupt), replay WAL
  segments after it ([reader rule](docs/wal_format.md)), truncate a torn tail, open a new segment.
- **Planner:** exact |S| from the bitmap, mean graph degree d̄, and a local probe of the query's
  level-0 neighbourhood; rules calibrated on the Day 13 sweep ([results](results/day13/planner_v2.md)).

Design write-up: [docs/DESIGN.md](docs/DESIGN.md). Decisions: [docs/adr/](docs/adr/README.md).

## Durability guarantees

With `SyncPolicy::EveryRecord`, every acknowledged insert/delete survives a process crash and a
simulated power loss:

| Test | Runs | Result |
|---|---|---|
| `kill -9` at a random moment (`scripts/crash_loop.sh`) | 500 at dim 16 + 20 at dim 128; 114,131 acked ops; 37 kills inside a checkpoint | 0 lost, 0 phantom |
| Simulated power loss on a fault-injecting filesystem (`powerloss_loop`) | 1,000 × 2 sync policies, with injected fsync/append failures | 0 violations |
| WAL / snapshot fuzzing, torn-tail truncation at every byte | unit tests (ASan) | all detected |

`EveryN` (32) trades durability for speed: ≤ 31 acked records may vanish on power loss (never on
`kill -9`). A failed fsync poisons the DB (never retried). Not tested: real power cuts, disks that
lie about flushes, network file systems. Details: [docs/DURABILITY.md](docs/DURABILITY.md).

| Sync policy (WSL2 ext4, dim 128) | inserts/s | p50 latency |
|---|---|---|
| EveryRecord (fsync per insert) | 449 | 1.6 ms |
| EveryN (fsync per 32) | 8,184 | — |
| None (OS decides) | 15,069 | — |

## Benchmark methodology

Full version: [docs/METHODOLOGY.md](docs/METHODOLOGY.md).

- One index per dataset (M=16, M0=32, efC=200, seed 42) saved as a snapshot and shared by every
  strategy; the same 1,000 queries for every point; queries are never inserted.
- Filters: 4 synthetic attributes; regimes independent / correlated / anti-correlated with the query
  (cluster-based), selectivity 0.1 %, 1 %, 10 %, 50 %, 100 %.
- Exact filtered ground truth (numpy, float64 re-rank, ties by id), verified against the C++
  brute force and the official SIFT1M ground truth (Gate 0).
- Compare at equal recall: sweep ef ∈ {16, 32, 64, 128, 256, 512}, report the best QPS at
  recall@10 ≥ 0.90 / 0.95 / 0.99. Recall@10 = |returned ∩ GT| / min(10, |S|).
- Warm-up pass, 3 timed repetitions, median (spread recorded), single thread pinned to one core;
  filter-mask conversion timed outside the query; distance computations recorded next to QPS.

| Item | Value |
|---|---|
| CPU | Intel Core i9-13900H (laptop, plugged in), benchmarks pinned to core 2 |
| OS / RAM | WSL2 Ubuntu, 7.6 GB |
| Compiler | GCC 13.3.0, `release` preset (RelWithDebInfo, -O3, -fno-omit-frame-pointer) |
| Distances | AVX2 + FMA (runtime dispatch) |
| Commit | results in `results/final/2026-12-20/` (commits recorded per point) |

## Results and findings

**Filtered search, SIFT1M** (best QPS at recall@10 ≥ 0.95; full table: `results/final/2026-12-20/summary.md`):

| filter | brute force | pre-filter | best graph strategy | auto (planner) | auto vs brute |
|---|---|---|---|---|---|
| independent 0.1 % | 1,594 | **15,255** | strict 11,933 | 13,396 | 8.4× |
| independent 10 % | 111 | 132 | **permissive 2,844** | 2,484 | 22× |
| independent 100 % | 31 | 27 | **post 5,475** | 4,752 | 152× |
| correlated 10 % | 111 | 134 | **permissive 6,045** | 4,811 | 43× |
| anti-correlated 10 % | 113 | 104 | **strict 150** | 144 | 1.3× |
| anti-correlated 50 % | **41** | 27 | strict 39 | 36 | 0.9× |

**Unfiltered search** (graph vs brute force at recall@10 ≥ 0.95): SIFT100k **77×**, SIFT1M **175×**
(≥ 0.99: 26× and 59×). Recall@10 at ef=100: SIFT100k 0.9958 (identical to hnswlib at the same
M/efC), SIFT1M 0.981.

| N (SIFT prefix) | build | peak RSS | recall@10 @ ef=100 | QPS @ ef=100 |
|---|---|---|---|---|
| 1,000 | 0.0 s | 5 MiB | 1.000 | 38,729 |
| 10,000 | 0.8 s | 15 MiB | 0.9995 | 22,998 |
| 100,000 | 18.8 s | 117 MiB | 0.9958 | 8,997 |
| 1,000,000 | 328 s | 1,139 MiB | 0.9810 | 6,054 |

**Why strict in-graph filtering breaks: percolation** (SIFT100k, d̄ = 19.75, independent filters;
`graph_diag --components`):

| selectivity s | d̄·s | components of the filtered graph | largest component | reachable from the query's entry | strict recall@10 |
|---|---|---|---|---|---|
| 0.1 % | 0.02 | 99 | 2 % | 0 % | (falls back to pre) |
| 1 % | 0.20 | 894 | 0.5 % | 0.03 % | (falls back to pre) |
| 10 % | 1.98 | 1,603 | 81 % | 52 % | 0.59 |
| 50 % | 9.9 | 24 | 99.95 % | 99.9 % | 0.96 |

The filtered graph falls apart near d̄·s ≈ 1 (s ≈ 5 %), as percolation theory predicts. Correlated
filters keep the graph connected far below that (passing degree 4.6–12.7 vs d̄·s = 0.03–2.0), which
is why strict search is the right choice there and the planner probes locally instead of trusting
global selectivity.

**Other measurements** (SIFT100k unless stated):

- SIMD: AVX2 kernels 9–10× the scalar kernel (d = 128, 960); end to end build 20.9 → 13.9 s,
  QPS @ ef=100 7,354 → 9,612 (search is memory-bound: before SIMD, 80 % of time was in L2,
  18 % in graph traversal; [profiling](docs/profiling/day06.md)).
- Threads (read-only, ef=100): 1 / 2 / 4 / 8 → 11.0k / 21.4k / 36.5k / 46.0k QPS (4.2× at 8 on
  the i9's mixed P/E cores), p99 159 → 282 µs.
- Parameters: M=16, efC=200 is the sweet spot (0.9958 at 1,410 distance computations/query);
  efC 400 doubles build time for ≤ +0.003 recall; M=32 only wins above 0.999
  ([sweep](results/param_sweep/param_sweep.md)).
- Snapshots: SIFT1M index (627 MiB) loads in 1.6 s with peak RSS 1.05× the file size.

**What surprised us:**

1. Building a per-query bitset element by element cost O(|S|), up to 4 ms/query at 100 % on
   SIFT1M, more than the search itself. Bulk conversion made graph strategies up to 25× faster.
2. Planner v1 used only global selectivity and was up to 10.6× slower than the best strategy on
   correlated/anti-correlated filters; a zero-distance-computation neighbourhood probe fixed it.
3. `std::shared_mutex` on glibc prefers readers: continuous searches starved inserts and
   checkpoints. We added a writer-priority turnstile.
4. Permissive search that hits its budget can return k poor results; treating "budget hit" as
   "fall back to pre-filter" took Gate 2 recall at 1 % selectivity from 0.77 to 1.00.
5. A code review found that truncating a torn WAL tail was never fsynced, so a second crash could
   resurrect the torn bytes; the fault-injection filesystem now models truncate durability.

## Design decisions

ADRs in [docs/adr/](docs/adr/README.md): why HNSW (vs IVF), stateless levels, heuristic neighbour
selection, exact selectivity from Roaring bitmaps, four strategies + budget + pre-filter fallback,
WAL format v1, poison-on-fsync-failure, snapshot format and retention, AVX2 via target attributes,
metrics (cosine stored raw), hnswlib only as a referee.

## Limitations and next steps

Single writer; deletes are tombstones until `Compact()` (which blocks writes for the rebuild); no
neighbour repair; no quantization; one machine. Anti-correlated filters at 10–50 % selectivity are
fundamentally scan-bound with a single graph. Next: ACORN-style predicate-aware construction,
filter-partitioned sub-indexes for anti-correlated workloads, a disk-resident index (DiskANN),
concurrent writers.

## References

- Malkov and Yashunin, Efficient and robust approximate nearest neighbor search using Hierarchical
  Navigable Small World graphs (HNSW).
- Patel et al., ACORN: Performant and Predicate-Agnostic Search Over Vector Embeddings and
  Structured Data.
- Gollapudi et al., Filtered-DiskANN.
- Lemire et al., Roaring bitmaps (CRoaring).
- LevelDB log format (WAL framing).
- ANN-Benchmarks (Aumüller, Bernhardsson, Faithfull).
- SIFT1M: TEXMEX corpus, INRIA.
