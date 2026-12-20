# PLAN — 20-day overview (index into docs/roadmap/)

Full detail for each day: `docs/roadmap/day-NN.md`. This file is the map, the local-first changes and the cut list.
Calendar: roadmap Day 1 = the first day you both work on it. Submission deadline: **20 Jan 2027**.

| Day | A (index & query) | B (storage, cluster & data) | Gate / ↔ |
|---|---|---|---|
| 1 | Repo, CMake presets, GoogleTest, CRoaring, CI | Cluster setup, SLURM, fvecs reader | ↔ house rules → CONTRIBUTING.md |
| 2 | Brute force, recall@k, bench CLI | Ground truth, k-means, synthetic metadata | ↔ freeze interfaces; **Gate 0** |
| 3 | HNSW layout, levels, search_layer | MetadataStore, Roaring, filter AST | |
| 4 | HNSW insert (simple), debugger | WAL spec, Env, PosixEnv, RecordingEnv | |
| 5 | Heuristic selection, hnswlib ref, 1M build | CRC32C, WalWriter | |
| 6 | (crossover) WalReader + replay | Profiling, FaultInjectionEnv | |
| 7 | ↔ VecDB v0, teach-back, buffer | ↔ | **Gate 1** |
| 8 | Four filter strategies, search budget | Snapshots | |
| 9 | First sweep, percolation diagnostics | Checkpoint, retention, fallback recovery | |
| 10 | AVX2/FMA kernels (L2, dot, cosine) | Crash harness, power-loss loop | |
| 11 | Runtime dispatch, prefetch | (crossover) Tombstones, deletes | |
| 12 | ↔ buffer, CLI (B), README skeleton | ↔ | **Gate 2** |
| 13 | Anti-correlated regime, SIFT1M sweep, M/efC sweep | Reader/writer concurrency, TSan | |
| 14 | Planner v1 | Compaction | |
| 15 | Planner v2 probe | NUMA scaling, sync benchmarks, data staging, queue final jobs | |
| 16 | ↔ final benchmarks | ↔ | |
| 17 | ↔ reproducibility, arXiv embeddings | ↔ | **Gate 3** |
| 18 | README, DESIGN.md, paper-search demo | Durability write-up, ADR 0003 | |
| 19 | ↔ code freeze, mock interviews, demo video | ↔ | |
| 20 | ↔ buffer, retro, release, submit | ↔ | |

## Local-first: working without the cluster (decided 2026-12-20)

**Neither A nor B can reach the cluster right now.** Development does **not** depend on it.
Keep asking the HPC admins about off-campus access (VPN / gateway host).

**Where things run until the cluster is reachable**
- Build, unit tests, sanitizers, durability tests: each laptop (WSL2 Ubuntu / Linux) + GitHub Actions CI.
- Data: SIFT1M (and later the first 100k of GIST1M) downloaded to `~/data` on the laptop; `data/` is a symlink to it.
- Ground truth and k-means: the same Python scripts with `device = "cuda" if available else "cpu"`.
  On CPU, use small query chunks (e.g. 100 queries × 1M base ≈ 400 MB per distance block).
  SIFT100k + 1,000 queries takes seconds; SIFT1M + 10k queries takes minutes.
- Profiling: `valgrind --tool=callgrind` if `perf` isn't usable in WSL.
- 1M-vector builds: run on a laptop in the background (or overnight) until the cluster is available.

**Substitutes while nobody has cluster access**
| Planned on the cluster | Instead |
|---|---|
| Day 1 B env report, partition, queue time | run `scripts/env_report.sh` on both laptops; record results in docs/cluster.md |
| A100 jobs (ground truth, k-means) | laptop CPU (same scripts, `device="cpu"`) |
| arXiv embeddings (Day 17) | free Kaggle / Colab GPU notebook, or CPU on a 50k–200k subset |
| Final benchmarks (Days 15–17) | the quieter laptop: on AC power, nothing else running, `taskset -c <core>`, warm-up + 5 reps, median; DC counts reported as the hardware-independent metric; hardware stated in README |
| Thread scaling to 64 cores / NUMA | scale to the laptop's physical cores, or take cut 4 |
| `perf` | `valgrind --tool=callgrind` |

**Decision point:** if nobody has cluster access by Day 13, use the substitutes for Days 15–17 and record it in `docs/adr/`.

## Cut list (cut in this order, only at Gates 1 and 2)
1 NEON · 2 pybind11 · 3 ACORN two-hop · 4 thread/sync mini-benchmarks · 5 planner v2 · 6 compaction ·
7 anti-correlated regime · 8 FaultInjectionEnv power loss · 9 deletes · 10 concurrency.
Never cut: hand-written HNSW vs brute force; WAL + recovery + kill -9 harness; 4 strategies + planner v1; SIMD;
the final chart; VectorForge musts (cosine, CLI bulk build, paper search, 1k/10k/100k/1M table, DESIGN.md).
Details: `docs/roadmap/risks-and-cuts.md`.
