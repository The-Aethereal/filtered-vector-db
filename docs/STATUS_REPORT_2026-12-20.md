# Status report, 2026-12-20

**Where we are:** Days 0–10 code is done and merged on the main line; Gates 0 and 1 pass. Gate 2
(Day 12) is next. Branches for planner, compaction, concurrency and the crash harness are in
flight, not yet integrated.

## Done per day
| Day | Delivered |
|---|---|
| 0–1 | Repo, CMake presets, GoogleTest, CRoaring, CI; fvecs reader; local-first setup (ADR 0001) |
| 2 | Frozen interfaces; brute force, recall@k, bench CLI; ground truth, k-means, synthetic metadata; **Gate 0 PASS** |
| 3 | HNSW layout, levels, search_layer; MetadataStore, Roaring, filter AST |
| 4 | HNSW insert, graph_diag; WAL spec, Env, PosixEnv, RecordingEnv |
| 5 | Heuristic neighbour selection, hnswlib reference check, SIFT1M build; CRC32C, WalWriter |
| 6 | WalReader + replay; profiling; FaultInjectionEnv |
| 7 | VecDB v0 (WAL-then-apply, one mutex, poison on I/O error); **Gate 1 PASS** |
| 8 | Four filter strategies with search budget and fallback; snapshots (save/load) |
| 9 | First sweep, percolation diagnostics (graph_diag --components); Checkpoint, retention, fallback recovery |
| 10 | AVX2/FMA kernels (L2, dot, cosine); crash harness (in flight) |

## Measured numbers
- SIFT100k, efC=200: recall@10 0.9958 at ef=100, equal to hnswlib.
- SIFT1M: recall@10 0.981 at ef=100 (0.9958 at ef=200); build 785 s scalar / 328 s AVX2, peak RSS 1139 MiB.
- Snapshot of SIFT1M: 627 MiB, saved in 2.5 s, loads in 1.62 s with peak RSS 658 MiB.
- AVX2 kernels: 8–12x faster than scalar.
- Profile: about 80% of time in L2 distance (perf), which motivated SIMD.
- Gate 1 (SIFT100k): 100k inserts 31.5 s (sync=none), replay 34.6 s, WAL 53.7 MiB, 1000 queries identical.
- Permissive strategy at selectivity 0.1%: budget_hit = 1.00 and fallback = 1.00, so the
  search budget is exhausted on every query and the fallback to pre-filtering answers it (recall 1.0, 14k QPS at |S|=100).

## In flight (branches, pending integration)
- Planner (Auto strategy; `VecDB::Search` still ignores the strategy argument on main).
- Compaction (rebuild without tombstones).
- Concurrency (shared_mutex split planned for Day 13).
- Crash harness (kill -9 loop, truncation fuzz).
- Gate 2 tool, CLI (`vecdb_cli`), ADR 0002, README skeleton.

## Risks
1. Gate 2 items need a green CI with ASan, which has not been run on the integrated branches.
2. Replay time (34.6 s for 100k) is slower than the insert path suggests; at 1M a WAL-only
   recovery would take minutes. Checkpoints keep this bounded; worth a profile.
3. Strict traversal fragments at low selectivity (island effect); the planner must route there.
4. 1M builds take 13 minutes single-threaded: use snapshots; no cluster access, so the laptop
   substitutes in docs/PLAN.md apply (7.6 GB RAM).
5. Integration conflicts between ~30 parallel branches: merge in small steps, full build and tests after each.
