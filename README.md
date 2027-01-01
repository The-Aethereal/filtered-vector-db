# filtered-vector-db

[![ci](https://github.com/The-Aethereal/filtered-vector-db/actions/workflows/ci.yml/badge.svg)](https://github.com/The-Aethereal/filtered-vector-db/actions/workflows/ci.yml)
![C++20](https://img.shields.io/badge/C%2B%2B-20-blue) ![license MIT](https://img.shields.io/badge/license-MIT-green)

**[Try it live](https://filtered-vector-db-production.up.railway.app):** a website that finds research papers by meaning, on top of this database.
On your own machine: `./run_site.sh` ([guide](web/README.md)).

[![Play the video: why filters break search by meaning, and how we fixed it](docs/vecdb-demo.jpg)](docs/vecdb-demo.mp4)

**[Watch the video](docs/vecdb-demo.mp4)** (4:45, with sound and captions): one question's way through the whole system, drawn from real searches by our own index.
[Full quality, 71 MB](https://github.com/The-Aethereal/filtered-vector-db/releases/download/v1.1.0/vecdb-demo.mp4). Animation and voices were made with AI.

A filtered vector database in C++20, built from scratch (HNSW + Roaring-bitmap filters + WAL and
snapshots) to measure **when each filtering strategy wins**, and a query planner that picks the
right one per query.

Team entry for ACM VectorForge (deadline 20 Jan 2027). MIT licence.

![Terminal demo: load, filtered search, kill -9 test, arXiv paper search](docs/demo.gif)

*One-minute terminal demo ([MP4](docs/demo.mp4)): real commands and output, only waiting time is shortened
([how it is recorded](scripts/record_demo.py)).*

**At a glance:** ~6.1k lines of engine C++, ~8.0k lines of tests (232 C++ tests), ~4.0k lines of tools;
dependencies are CRoaring (bitmaps) and GoogleTest/Google Benchmark only. Recall@10 0.9958 on SIFT100k
(identical to hnswlib), 0.981 on SIFT1M; filtered search up to 152× brute force; 0 acknowledged
writes lost across 500+ `kill -9` runs and 2,000 simulated power losses.

**Contents:** [Project status](#project-status) · [The chart](#the-chart) ·
[Quickstart](#quickstart) · [Architecture](#architecture) · [Durability](#durability-guarantees) ·
[Methodology](#benchmark-methodology) · [Results](#results-and-findings) ·
[Paper search](#application-arxiv-paper-search) ·
[Testing and reproducibility](#testing-and-reproducibility) · [Repository guide](#repository-guide) ·
[Limitations](#limitations-and-next-steps)

## Project status

**v1.1.0.** All VectorForge requirements (FR1–FR10) are implemented, tested and measured.

| Gate | What it checks | Result |
|---|---|---|
| 0 | C++ brute force == Python exact ground truth (and official SIFT1M GT) | PASS 2026-12-20 |
| 1 | WAL replay after reopen returns identical results (100k inserts, 1,000 queries) | PASS 2026-12-20 |
| 2 | All four strategies + planner correct on filtered queries; CI, ASan, CLI | PASS 2026-12-20 |
| 3 | One command (`scripts/reproduce.sh`) rebuilds and reproduces the reference numbers | PASS 2026-12-21; second machine (AMD EPYC, GCC 15.1) PASS 2026-12-26; recall Δ 0.0000 on 6 points both times |

Done: hand-written HNSW, Roaring-bitmap filters with a small query language, four filtering
strategies and a planner (v3), WAL + snapshots + crash recovery, deletes and compaction, SIMD
(AVX2/NEON), concurrent readers, CLI, C API + Python bindings, final benchmarks on SIFT100k and
SIFT1M, design docs and ADRs.

Added since: paper search measured on 100,000 arXiv papers ([results](#application-arxiv-paper-search)),
a recorded terminal demo, the metric recorded in the WAL header, vector counts in `vecdb stats`, and the
planner's choice in every search output.

**New in v1.1** ([CHANGELOG](CHANGELOG.md), [measurements](results/v1.1/README.md)): a website for the paper search; every tool opens
every database from its directory alone; searches go on during checkpoints and compactions; batch insert, search effort and
statistics in C and Python; automatic checkpoints; a planner that no longer loses recall on clustered data; one paper question in 5 ms
instead of 8.8 s; [15 bugs](docs/BUG_HUNT.md) found by attacking it, and [23 complaints about similar tools](docs/COMPETITOR_REVIEWS.md)
checked against it.

v1.0.1 fixes bugs found by a review after v1.0: index settings and vectors that could lose data or break
searches are now refused, and attribute names are checked on reopen ([CHANGELOG](CHANGELOG.md)).

Not tested: NEON kernels on real ARM hardware.

Picking the project up: [docs/agent/HANDOFF.md](docs/agent/HANDOFF.md) (state, rules, next steps),
[docs/status/](docs/status/) (per-person status), [CHANGELOG.md](CHANGELOG.md).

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

**Fastest look, with only Docker installed** (builds the engine, then runs a one-minute demo):

```bash
docker build -t vecdb https://github.com/The-Aethereal/filtered-vector-db.git && docker run --rm vecdb
```

**From source** on Linux or WSL (on Windows, clone inside the WSL home directory, not under `/mnt/c`):

```bash
# Ubuntu 24.04; elsewhere: CMake 3.25+, Ninja, a C++20 compiler (GCC 11+ or Clang) and Python 3
sudo apt install build-essential cmake ninja-build git curl python3-venv
git clone https://github.com/The-Aethereal/filtered-vector-db && cd filtered-vector-db
cmake --preset release && cmake --build --preset release
scripts/fetch_sift.sh                      # SIFT1M (TEXMEX) into $DATA_DIR/sift (default ~/data), links ./data
python3 -m venv .venv && . .venv/bin/activate
pip install -r scripts/requirements.txt    # numpy, matplotlib (+ hnswlib, referee only)
scripts/make_derived.sh sift100k           # attributes, k-means clusters, exact filtered ground truth
build/release/bench_filtered --dataset sift100k --strategy auto --regime indep,corr,anti --t 1,10,100,1000
```

Verification loop: `scripts/check.sh [debug|asan|tsan|release]`. Data pipeline: `scripts/README_data.md`.

CLI (`build/release/vecdb`):

```bash
vecdb load-fvecs --dir /tmp/db --file data/sift/sift_base.fvecs --limit 100000 \
                 --attrs data/derived/sift100k/attrs.ivecs --attr-names sel,category,day,cluster
vecdb search --dir /tmp/db --query-file data/sift/sift_query.fvecs --row 0 --k 10 \
             --filter "category = 3 AND day BETWEEN 0 AND 89" --strategy auto
vecdb delete --dir /tmp/db --id 42 && vecdb checkpoint --dir /tmp/db
```

`vecdb --help` lists every command. A database remembers its settings, so only `create` and a first `load` need them.

Python: `python/vecdb.py` wraps the C API in `include/vecdb/c_api.h` with ctypes and takes the same
filters ([docs/python.md](docs/python.md)).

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
src/db/          VecDB: open/recover, insert, remove, search, checkpoint, compact; settings file; C API
web/             the paper search website: API, page, sample data, Docker image
```

- **Write path:** writer mutex → validate → WAL append + fsync (per `SyncPolicy`) → apply under the
  exclusive state lock → ack. Readers take a shared lock; waiting writers get priority. `InsertBatch` shares one
  fsync. Checkpoints and compactions hold the writer mutex only, so searches go on (ADR 0016).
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

## Application: arXiv paper search

**The website** ([web/README.md](web/README.md)) searches 9,762 bundled papers, or 100,000 with the full data set, and shows for each
question what the planner chose and how all four strategies compare. A question takes about 5 ms on the server.

`paper_search` answers questions over 100,000 arXiv papers (title + abstract, embedded with
`all-MiniLM-L6-v2`, 384-d, cosine), with filters on category, year, month and archive:

```console
$ python3 scripts/arxiv/ask.py "graph neural networks for molecules" --k 3 \
      --db data/arxiv/db100k --data data/arxiv/d100k --filter "category=cs.LG year>=2020"
--- without filter ---
strategy: post (chosen by the planner) | 0.37 ms | dist_comps=1298 hops=112
 1. [0.2365] GemNet: Universal Directional Graph Neural Networks for Molecules [physics.comp-ph 2021-06, ...]
 2. [0.2576] Graph neural networks to learn joint representations of disjoint molecular graphs [cs.CE 2022-10, ...]
 3. [0.2612] Incompleteness of graph neural networks for points clouds in three dimensions [stat.ML 2022-01, ...]
--- with filter ---
strategy: strict (chosen by the planner) | 0.24 ms | dist_comps=776 hops=112
 1. [0.2903] FragNet: A Graph Neural Network for Molecular Property Prediction with Four Levels of ... [cs.LG 2024-10, ...]
 2. [0.3150] GraphXForm: Graph transformer for computer-aided molecular design [cs.LG 2024-11, ...]
 3. [0.3202] A graph representation of molecular ensembles for polymer property prediction [cs.LG 2022-05, ...]
```

Measured on 1,000 held-out papers as queries against exact ground truth (one laptop core):

| filter | papers passing | recall@10 | planner, mean | exact scan, mean |
|---|---|---|---|---|
| none | 100,000 | 0.996 | **0.31 ms** | 11.3 ms |
| year ≥ 2022 | 48,733 | 0.991 | **0.33 ms** | 8.2 ms |
| category = cs.LG | 8,302 | 0.986 | 0.96 ms | 0.97 ms |
| category = cs.CV, year ≥ 2022 | 6,209 | 0.992 | 0.58 ms | 0.57 ms |
| category = math.CO | 3,026 | 0.999 | 0.24 ms | 0.21 ms |

The planner is 25–37× faster than scanning when most papers pass. When a filter leaves under 10 % of the
corpus, a scan is already fast; the planner picks it for most queries and matches it to within 25 %.
All ten filters: [results/arxiv/2026-12-26_d100k.md](results/arxiv/2026-12-26_d100k.md); how to build it:
[docs/arxiv_dataset.md](docs/arxiv_dataset.md) (no login needed).

## Testing and reproducibility

- `scripts/check.sh [debug|asan|tsan|release]`: configure, build and run the 232 unit/integration
  tests in under a minute. CI runs GCC and Clang × debug / ASan / release, a ThreadSanitizer subset for the
  concurrency tests, the Docker image with its demo, and a format check on every push.
- Differential tests against brute force and Python ground truth; WAL and snapshot fuzzing;
  fault-injection filesystem (`FaultInjectionEnv`) for power-loss and failed-fsync cases.
- Long-running loops (not in CI): `scripts/crash_loop.sh` (`kill -9`), `build/release/powerloss_loop`.
- `scripts/reproduce.sh`: environment report → build → Gate 0 → Gate 1 → reduced benchmark →
  compare with [results/reference/repro_reference.json](results/reference/repro_reference.json)
  (recall within ±0.005). Reproduced on two machines with different CPUs and compilers
  ([docs/GATES.md](docs/GATES.md), [docs/REPRODUCE.md](docs/REPRODUCE.md)).
- Full benchmark: `scripts/final_bench.sh` (resumable; `--sift1m` for the 1M run), then
  `scripts/aggregate_results.py` for tables and plots.

## Repository guide

| Where | What |
|---|---|
| `src/`, `include/vecdb/` | the engine (see [Architecture](#architecture)) |
| `tools/` | `vecdb` CLI, `bench_filtered`, `graph_diag`, `gate1`/`gate2`, `crash_harness`, `powerloss_loop`, `bench_threads`, `bench_sync`, `paper_search` |
| `tests/` | GoogleTest unit and integration tests |
| `scripts/` | data download and derivation, ground truth, sweeps, plots, reproduce, hnswlib referee |
| `python/` | ctypes bindings over the C API |
| `web/`, `run_site.sh` | the paper search website |
| `results/` | committed benchmark outputs (`final/2026-12-20`, `day13`, `param_sweep`, `scaling`, `reference`) |
| [docs/DESIGN.md](docs/DESIGN.md) | design write-up |
| [docs/FR_TABLE.md](docs/FR_TABLE.md) | VectorForge requirements → code, tests, evidence |
| [docs/GATES.md](docs/GATES.md) | gate criteria and results |
| [docs/DURABILITY.md](docs/DURABILITY.md), [docs/wal_format.md](docs/wal_format.md), [docs/snapshot_format.md](docs/snapshot_format.md) | storage guarantees and on-disk formats |
| [docs/METHODOLOGY.md](docs/METHODOLOGY.md) | benchmark method |
| [docs/INTERVIEW_PREP.md](docs/INTERVIEW_PREP.md) | questions and answers about every design choice |
| [docs/PLAN.md](docs/PLAN.md), `docs/roadmap/` | the 20-day plan |
| [AGENTS.md](AGENTS.md) | rules for AI coding agents working on the repo |

## Design decisions

ADRs in [docs/adr/](docs/adr/README.md): why HNSW (vs IVF), stateless levels, heuristic neighbour
selection, exact selectivity from Roaring bitmaps, four strategies + budget + pre-filter fallback,
WAL format v1, poison-on-fsync-failure, snapshot format and retention, AVX2 via target attributes,
metrics (cosine stored raw), hnswlib only as a referee, settings stored with the data, maintenance next to searches, batch
inserts, planner v3.

## Limitations and next steps

Single writer, and writes wait for checkpoints and compactions (searches do not); deletes are tombstones until a compaction; no
neighbour repair; every vector in memory at full size (no quantization); single node; Linux only. Attributes are
numbers, one value each, fixed when the database is created, and changing one means inserting the vector again. Anti-correlated filters at 10–50 % selectivity are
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
