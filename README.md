# filtered-vector-db

A filtered vector database in C++20, built from scratch to measure when each filtering strategy wins.

> Demo video: <!-- TODO: public demo-video link (must open without permission) -->

Team entry for ACM VectorForge (deadline 20 Jan 2027). Status: work in progress (roadmap day 9 of 20); sections marked TODO are filled in as measurements land.

## The chart

<!-- TODO: final chart (docs/roadmap/final-outputs.md "headline figure": recall@10 and best QPS at recall >= 0.90 vs selectivity 0.1%..100%, one line per strategy, planner as a thick line; correlated / anti-correlated as small multiples) -->

<!-- TODO: three-sentence reading of the chart, written once the filtered results exist -->

## Quickstart

```bash
git clone https://github.com/The-Aethereal/filtered-vector-db && cd filtered-vector-db
cmake --preset release && cmake --build --preset release
scripts/fetch_sift.sh                       # downloads SIFT1M (TEXMEX) into $DATA_DIR/sift (default ~/data), links ./data
build/release/bench_filtered --dataset sift100k --regime indep --t 10 --queries 1000
```

`bench_filtered` options: `--dataset sift10k|sift100k|sift1m|custom:<N>`, `--regime`, `--strategy brute|pre|post|strict|permissive`, `--t`, `--queries`, `--k`, `--M`, `--efc`, `--ef`, `--out <file>.json`, `--gate0`. Usage examples are at the top of `tools/bench_filtered.cc`. Run inside your Linux/WSL home directory, not under `/mnt/c`. See `SETUP.md` and `scripts/README_data.md` for ground truth and attribute generation.

Verification loop: `scripts/check.sh [debug|asan|tsan|release]` (configure + build + ctest).

CLI example: <!-- TODO: vecdb_cli build + search example; the CLI (tools/vecdb_cli.cc) does not exist yet -->

## VectorForge requirements (FR1-FR10)

<!-- TODO: FR table is written by another agent in docs/FR_TABLE.md -->
See [docs/FR_TABLE.md](docs/FR_TABLE.md) for the mapping of FR1-FR10 to source files, tests and evidence.

No FAISS, hnswlib, Annoy, Milvus, ChromaDB or Pinecone in the engine. hnswlib appears only as an external reference line (`scripts/hnswlib_ref.py`). PyTorch is used only for exact ground truth and k-means during data preparation.

## Architecture

Modules (see [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the table and key interfaces):

```
include/vecdb/   public API (db.h, status.h)
src/core/        types, Status/Result, byte order helpers, aligned buffers
src/distance/    L2 / dot / cosine kernels (scalar today; AVX2 planned)
src/index/       HnswIndex, BruteForce, visited-list pool, search stats
src/meta/        schema, columns, Roaring bitmaps, filter AST + evaluator
src/storage/     Env (Posix / Recording / FaultInjection), CRC32C, WAL, snapshots
src/query/       the four filter strategies (planner: planned)
src/db/          VecDB facade: open/recover, insert, remove, search, checkpoint
```

- Write path: lock, validate, append to WAL, fsync (per `SyncPolicy`), apply to index and metadata, ack. Writes go to storage first, then into memory; the index never does file I/O.
- Recovery path: load the newest valid snapshot, replay WAL segments written after it (the WAL reader rule is in [docs/wal_format.md](docs/wal_format.md)), then open a new segment. Snapshot layout: [docs/snapshot_format.md](docs/snapshot_format.md).
- Filter strategies implemented in `src/query/strategies.h`: pre-filter (brute force over the bitmap), post-filter, strict in-graph, permissive in-graph with a distance-computation budget; fallback to pre-filter if fewer than min(k, |S|) results.
- <!-- TODO: link DESIGN.md once written -->

## Durability guarantees

Implemented so far: CRC32C-framed WAL with a torn-tail reader rule, atomic snapshots (write to `snap.tmp`, fsync, rename, fsync directory), save(load(f)) byte-identical for index and metadata, a recording Env that checks fsync ordering call by call, and a fault-injection Env for simulated power loss.

<!-- TODO: replace with the final statement once the harnesses have run: "With SyncPolicy::EveryRecord, every acknowledged insert/delete survives process crash (verified: N kill -9 runs) and simulated power loss (verified: N fault-injection runs) ... A bulk build is not durable until its final checkpoint. Not tested: real power loss, disk firmware lying about flushes, network file systems." Do not publish run counts before they are measured. -->

## Benchmark methodology

Condensed from [docs/roadmap/final-outputs.md](docs/roadmap/final-outputs.md):

- One index per dataset (M=16, M0=32, efC=200, seed 42) shared by every strategy; the same queries for every point; queries are never inserted.
- Compare at equal recall: sweep ef (and the post-filter oversample) and keep the Pareto frontier; planner parameters fitted on query half A, evaluated on half B.
- Exact filtered ground truth computed with PyTorch and verified against the C++ brute force (Gate 0).
- Recall@10 = |returned and GT| / min(10, |S|), averaged over queries; ties matched by distance. VectorForge divides by K; this project divides by min(K, |S|). They are identical for unfiltered search.
- Warm-up pass, 5 timed repetitions, median with min-max; QPS and p50/p99 latency, distance computations per query recorded next to QPS; build time and memory reported separately. Each results JSON stores commit, compiler flags, CPU, seeds and all parameters.

Hardware for the numbers below (as of 2026-12-20):

| Item | Value |
|---|---|
| CPU | Intel i9-13900H laptop |
| OS | WSL2 Ubuntu, 7.6 GB RAM |
| Distances | scalar (no SIMD yet) |
| Build | `release` preset (RelWithDebInfo) |

<!-- TODO: final hardware table (compiler version, pinned core, final run machine) -->

## Results and findings

Measured so far (2026-12-20, laptop above, scalar distances, M=16, efC=200):

| Dataset | recall@10 @ ef=100 | recall@10 @ ef=400 | Notes |
|---|---|---|---|
| SIFT100k | 0.9958 | 0.9999 (identical to hnswlib) | level-0 mean degree 19.75; build 13.9 s (AVX2), peak RSS 117 MiB |
| SIFT1M | 0.9810 | — (0.9958 @ ef=200) | level-0 mean degree 21.11; build 328 s (AVX2), peak RSS 1139 MiB; snapshot 627 MiB loads in 1.6 s |

- Gate 0: C++ brute force equals the Python ground truth (PASS on sift100k; official SIFT1M ground truth also matches).
- Profile (perf, SIFT100k, build + 1000 searches; [docs/profiling/day06.md](docs/profiling/day06.md)): about 80% of time in the scalar L2 distance, 18% in `search_layer`. WSL2 exposes no hardware counters, so IPC and cache misses are not measured yet.
- Synthetic observation: strict in-graph filtering gets recall about 0.35 at 10% selectivity (disconnected islands) and at least 0.9 at 30%; the percolation analysis is next (`graph_diag --components`).

<!-- TODO: per-regime small multiples (independent / correlated / anti-correlated) -->
<!-- TODO: component-count (percolation) and directed-reachability plot -->
<!-- TODO: SIMD speedup table (AVX2 vs scalar, end-to-end query speedup) -->
<!-- TODO: thread-scaling plot -->
<!-- TODO: 1k / 10k / 100k / 1M unfiltered table with speedup over brute force at recall >= 0.90 and >= 0.95 -->
<!-- TODO: SIFT100k M / efC trade-off plots -->
<!-- TODO: filtered results (recall and QPS per strategy and selectivity; planner vs best strategy) -->
<!-- TODO: paper-search demo (scripts/embed_arxiv.py, scripts/paper_search.py; not written yet) -->
<!-- TODO: what surprised us -->

## Design decisions

ADRs live in [docs/adr/](docs/adr/) (currently: local-first development, CRoaring via FetchContent).

<!-- TODO: ADRs for why HNSW, exact selectivity from bitmaps, writer mutex + global shared_mutex, what was cut and why -->

## Limitations and next steps

Current scope gaps: no planner yet, strategy argument ignored by `VecDB::Search` in v0, single mutex (shared_mutex planned), scalar distances only. Planned limitations to state in the final version: single writer, no neighbor repair, compaction blocks the DB for the whole rebuild, no quantization. Future work: concurrent writers, disk-resident index (DiskANN), neighbor repair, ACORN-style index construction.

## References

- Malkov and Yashunin, Efficient and robust approximate nearest neighbor search using Hierarchical Navigable Small World graphs (HNSW).
- Patel et al., ACORN: Performant and Predicate-Agnostic Search Over Vector Embeddings and Structured Data.
- Gollapudi et al., Filtered-DiskANN.
- Lemire et al., Roaring bitmaps (CRoaring).
- LevelDB log format (WAL framing).
- ANN-Benchmarks (Aumuller, Bernhardsson, Faithfull).
- SIFT1M: TEXMEX corpus, INRIA.
