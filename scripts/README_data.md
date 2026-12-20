# Data preparation scripts

Run from the repo root, in this order (needs numpy + torch; uses CUDA if available):
1. `python3 scripts/kmeans.py --dataset sift100k --data-dir data`        (clusters, centroids, query rankings)
2. `python3 scripts/gen_attrs.py --dataset sift100k --data-dir data`     (attrs.ivecs)
3. `python3 scripts/ground_truth.py --dataset sift100k --data-dir data --check-official`  (gt/*)
Datasets: sift10k, sift100k, sift1m, or `custom:<N>` (first N base vectors, for tests).
Use `--queries 100` for smoke tests. Outputs go to `data/derived/<dataset>/` (formats: docs/data.md).
Laptop CPU, rough: sift100k ~1-3 min total (k-means ~1 min, GT ~1 min per 1k queries); sift1m k-means ~10-20 min, GT ~10+ min per 1k queries (use a GPU for 10k queries).
Self-test on synthetic data: `python3 scripts/test_data_scripts.py`
