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

## Hardware / software table (fill in per run, copy from `$OUT/env.md`)

| Item | Reference machine | Reproduction machine |
|---|---|---|
| Date / commit | | |
| CPU model, cores | | |
| RAM | | |
| OS / kernel (WSL?) | | |
| Compiler, CMake | | |
| Python, numpy, torch | | |
| GPU (k-means / GT) | | |
| Build type / SIMD | RelWithDebInfo / see `env.md` | |

## Expected runtimes (sift100k, laptop CPU, rough; update after the first real run)

| Step | Time |
|---|---|
| Fetch SIFT1M (~160 MB download) | 1-5 min |
| Derived data (k-means, attrs, GT) | 3-5 min (`README_data.md`) |
| Release build | 2-5 min |
| Gate 0 | < 2 min |
| Gate 1 | 1-3 min |
| Reduced benchmark (6 points, each builds an HNSW over 100k) | 5-10 min |
| Total | ~15-30 min |
