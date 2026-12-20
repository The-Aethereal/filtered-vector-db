# Data formats (contract between C++ and Python — change only with an ADR)

All files use the TEXMEX vecs format read by `src/io/vecs.h`: per record an int32 `dim`, then `dim`
little-endian 4-byte values (float32 in `.fvecs`, int32 in `.ivecs`).

## Raw datasets (`data/` → `~/data`, from `scripts/fetch_sift.sh`)
- `data/sift/sift_base.fvecs` 1M×128, `sift_query.fvecs` 10k×128, `sift_groundtruth.ivecs` 10k×100 (unfiltered, official).
- A dataset name selects a **prefix** of the base file: `sift10k`, `sift100k`, `sift1m` = first 10k / 100k / 1M base vectors.
  Queries are always the first `Q` rows of `sift_query.fvecs` (default all 10,000). Queries are never inserted.
- GIST (from `scripts/fetch_gist.sh`): `data/gist/gist_base.fvecs` 1M×960, `gist_query.fvecs` 1k×960,
  `gist_groundtruth.ivecs` 1k×100. Names `gist100k`, `gist1m` = first 100k / 1M base vectors; queries are the
  first `Q` rows of `gist_query.fvecs` (at most 1,000). Derived files go to `data/derived/gist100k/` as for SIFT.

## Derived files: `data/derived/<dataset>/`
| File | Shape | Meaning | Written by |
|---|---|---|---|
| `clusters.ivecs` | N×1 | k-means cluster id of each base vector (k = 1000) | `kmeans.py` |
| `centroids.fvecs` | k×d | cluster centres | `kmeans.py` |
| `cluster_sizes.ivecs` | k×1 | number of base vectors per cluster | `kmeans.py` |
| `query_clusters.ivecs` | Q×k | for each query, all cluster ids sorted by centroid distance, **nearest first** | `kmeans.py` |
| `attrs.ivecs` | N×4 | columns: 0 `sel` (0–999), 1 `category` (0–99, Zipf), 2 `day` (0–364), 3 `cluster_id` | `gen_attrs.py` |
| `gt/<regime>_s<t>.ivecs` | Q×10 | exact filtered top-10 base ids, nearest first; `-1` pads when fewer than 10 pass | `ground_truth.py` |
| `gt/<regime>_s<t>.fvecs` | Q×10 | matching squared-L2 distances; `+inf` for padding | `ground_truth.py` |
| `gt/<regime>_s<t>_card.ivecs` | Q×1 | \|S\| = number of base vectors that pass the filter for that query | `ground_truth.py` |
| `gt/<regime>_s<t>_nclusters.ivecs` | Q×1 | cluster regimes only: how many clusters of the query's ranking the filter uses | `ground_truth.py` |

## Attributes
- `sel`: a random permutation of ranks, `sel[i] = perm[i] * 1000 // N`, so every value 0–999 has exactly N/1000 vectors.
- `category`: Zipf over 100 values (s = 1.1), `day`: uniform 0–364. Seed 42 for everything (numpy `default_rng(42)`).

## Filters: regime × selectivity
`t ∈ {1, 10, 100, 500, 1000}` ↔ target selectivity s = t/1000 ∈ {0.1%, 1%, 10%, 50%, 100%}.
- `indep`: pass ⇔ `sel < t` (same for every query).
- `corr`: take the query's clusters **nearest first** from `query_clusters`, adding whole clusters until their total size ≥ s·N; pass ⇔ `cluster_id ∈` those clusters. `t = 1000` ⇒ all clusters.
- `anti`: the same with the query's clusters **farthest first**.
The number of clusters used is saved in `_nclusters`, so C++ rebuilds exactly the same filter.

## Distances and ties
Squared L2 (`sum (a-b)^2`) in float32. SIFT values are integers, so its distances are exact in float32 and
ties are common: compare results **by distance**, not only by id (see `recall@k` in `src/eval/recall.h`).
For real-valued data (GIST) match distances within a 1e-5 relative tolerance.
