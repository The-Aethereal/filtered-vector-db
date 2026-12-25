# Reproducing the headline results

One command, from a clean clone:

```
git clone <repo> && cd filtered-vector-db
./scripts/reproduce.sh
```

Run it inside the Linux filesystem (WSL: `~/vecdb`, not `/mnt/c`). Needs: g++ 11+, cmake, ninja, curl, python3 with numpy + torch (CUDA used if present).
Options: `--skip-data` (reuse `data/`), `--bless` (write the reference from this run). Env: `DATASET` (default `sift100k`), `QUERIES` (default 200), `REPRO_OUT`.

## What it does

| Step | Command | Pass condition |
|---|---|---|
| 1 | `scripts/env_report.sh` | written to `$OUT/env.md` |
| 2 | `scripts/fetch_sift.sh` | file sizes verified |
| 3 | `kmeans.py`, `gen_attrs.py`, `ground_truth.py --check-official` | exit 0 |
| 4 | `cmake --preset release && cmake --build --preset release` | builds with -Werror |
| 5 | `bench_filtered --gate0` | C++ brute force == Python GT (Gate 0) |
| 6 | `gate1` | WAL replay gives identical results (Gate 1) |
| 7 | `bench_filtered` on 6 (strategy, regime, t) points, HNSW M=16 efc=200 ef=100 | exit 0 |
| 8 | `scripts/check_repro.py` against `results/reference/repro_reference.json` | recall within +-0.005 |

Results and logs go to `results/repro/<date>_<commit>/` (not part of the reference).

## What "reproduced" means

- Gate 0 and Gate 1 pass.
- Every reference point has recall within +-0.005 of the reference (HNSW build is deterministic for a given binary and insert order; larger drift needs an explanation).
- QPS is reported with its percent change but does not gate here. The full Gate 3 (Day 17) additionally requires QPS within +-5% when rerun on another day on the same node type; use the full final benchmark for that, not this reduced one.
- Any point outside tolerance is written up as an anomaly (cause, evidence) before the numbers are used.

## Reference numbers

`results/reference/repro_reference.json` holds the 6 blessed points (2026-12-21, commit b0c20e4, sift100k,
200 queries, i9-13900H laptop). To replace them, run `./scripts/reproduce.sh --bless` on the reference
machine, review the diff and commit it.

## Machines

| Item | Reference machine | Reproduction machine |
|---|---|---|
| Date / commit | 2026-12-21 / b0c20e4 | 2026-12-26 / a2bdeb9 |
| CPU | Intel i9-13900H laptop | 2× AMD EPYC 7313, 16 cores allocated |
| RAM | 7.6 GB (WSL) | 503 GB (32 GB allocated) |
| OS | WSL2 Ubuntu 24.04 | Rocky Linux 8.10 |
| Compiler, CMake | GCC 13.3, 3.28 | GCC 15.1.0, 4.5.1 |
| Build type / SIMD | RelWithDebInfo, AVX2 + FMA | RelWithDebInfo, AVX2 + FMA |
| Recall Δ on the 6 points | reference | 0.0000 |

## Measured runtimes (sift100k)

| Step | Laptop (WSL2, slow fsync) | Prajna (16 cores) |
|---|---|---|
| Fetch SIFT1M (160 MB) | 78 s | 3 s (local copy) |
| Derived data (k-means, attrs, GT) | 66 s | 52 s |
| `reproduce.sh` (build, Gates 0 and 1, 6 benchmark points) | 1,120 s | 166 s |

Gate 1 fsyncs 100,000 inserts one by one, so disk sync speed decides most of the difference.
