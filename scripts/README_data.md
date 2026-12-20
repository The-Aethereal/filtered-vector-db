# Data preparation scripts

Needs only numpy (CPU, BLAS matmul; no torch, no GPU). Run from the repo root.

One shot (kmeans -> attrs -> ground truth, timed, resumable):
`scripts/make_derived.sh sift1m [--data-dir data] [--queries N] [--force] [--check-official]`

Or step by step:
1. `python3 scripts/kmeans.py --dataset sift1m --data-dir data`        (clusters, centroids, query rankings)
2. `python3 scripts/gen_attrs.py --dataset sift1m --data-dir data`     (attrs.ivecs)
3. `python3 scripts/ground_truth.py --dataset sift1m --data-dir data --check-official`  (gt/*, all 3 regimes: indep, corr, anti)

Datasets: sift10k, sift100k, sift1m, or `custom:<N>` (first N base vectors, for tests).
Use `--queries 100` for smoke tests. Outputs go to `data/derived/<dataset>/` (formats: docs/data.md).

## Resuming
- Finished outputs are skipped (`kmeans.py` if its 4 files exist; `ground_truth.py` per (regime, t)). `--force` redoes.
- Files are written to `*.tmp` then renamed, so a killed run never leaves a truncated file that looks finished.
- `kmeans.py` checkpoints centroids every iteration (`.kmeans_ckpt.npz`); `ground_truth.py` checkpoints partial results every
  20 chunks (`gt/.partial.npz`, ~13 MB for 10k queries). Re-run the same command to continue; changed parameters start over.
  Delete the dataset's derived dir (or use `--force`) after changing `--k`/`--iters`/seed semantics.

## Memory and runtime (estimates, 7.6 GB RAM laptop, 2-4 cores, no GPU)
Measured on a 100k x 128 synthetic set with 2 shared cores; sift1m numbers are linear extrapolation, not measured.
- `kmeans.py` sift1m: peak ~0.7 GB (base 512 MB + 80 MB distance blocks of 20000 x 1000). ~7-15 s/iteration, 20 iterations: ~3-5 min.
- `gen_attrs.py`: a few seconds, ~100 MB.
- `ground_truth.py` sift1m, 10k queries, 15 (regime, t): peak ~1.0 GB (base 512 MB + 128 MB distance block for `--chunk 32`
  + id lists). Block size is `chunk x N x 4` bytes: keep `--chunk` <= 64 to stay under ~250 MB. ~0.1 s/query: ~15-30 min total;
  1k queries ~2-3 min (use for development sweeps), 100 queries for smoke tests.
- Disk: query_clusters.ivecs 10k x 1000 x 4 = 40 MB, gt/ ~15 x 10k x 10 x 8 = ~12 MB, clusters 4 MB.

Self-test on synthetic data (incl. resume/skip): `python3 scripts/test_data_scripts.py`
