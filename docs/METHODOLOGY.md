# Benchmark methodology

How every number and chart in this project is produced. Definitions here were checked against the
code (`src/eval/recall.h`, `src/eval/filters.h`, `tools/bench_filtered.cc`, `scripts/ground_truth.py`,
`scripts/gen_attrs.py`, `scripts/kmeans.py`, `scripts/final_bench.sh`). Where the project did less than
the plan (`docs/roadmap/final-outputs.md`) asked, see "Differences from the plan" at the end. Data file
formats: `docs/data.md`.

## 1. Datasets
- SIFT1M (128-d, float32, squared L2). A dataset name selects a **prefix** of `sift_base.fvecs`:
  `sift10k`, `sift100k`, `sift1m` (first 10k / 100k / 1M vectors). The unfiltered scaling suite also
  uses 1k.
- Queries are the first `Q` rows of `sift_query.fvecs` (10,000 available). **Queries are never
  inserted** into the index.
- Fetched by `scripts/fetch_sift.sh` into `data/sift/`; derived files live in
  `data/derived/<dataset>/` (`docs/data.md`).

## 2. Attributes and filter regimes
Synthetic attributes (`scripts/gen_attrs.py`, numpy `default_rng(42)`):
- `sel`: `perm[i] * 1000 // N` for a random permutation, so each value 0-999 has exactly N/1000 vectors.
- `category`: Zipf over 100 values (s = 1.1); `day`: uniform 0-364; `cluster_id`: k-means (k = 1000,
  20 Lloyd iterations, seed 42, `scripts/kmeans.py`).

Filter = regime x selectivity `t` in {1, 10, 100, 500, 1000}, i.e. target s = t/1000 in
{0.1%, 1%, 10%, 50%, 100%} (`eval::build_mask`, mirrored in `ground_truth.py`):
- `indep`: pass iff `sel < t`; identical for every query, |S| = t*N/1000.
- `corr`: add the query's clusters nearest-first (`query_clusters.ivecs`) until total size >= s*N
  (integer test `cum*1000 >= t*N`); pass iff `cluster_id` is in that set. The filter correlates
  with the query, so |S| varies per query (mean reported as `mean_card`).
- `anti`: same, farthest-first.
The number of clusters used per query is stored (`*_nclusters.ivecs`) so C++ rebuilds the identical mask.

## 3. Ground truth
- Exact, computed once by `scripts/ground_truth.py` (GPU if available, else CPU torch). A float32
  matmul pass picks k+50 candidates per (query, mask); the final top-10 uses **float64** squared
  distances, sorted by (distance, id), so ties break by smaller id.
- Output per (regime, t): ids (`-1` pads when |S| < 10), distances (`+inf` pads), `|S|` per query.
- **Gate 0**: `bench_filtered --dataset sift100k --gate0 --strategy brute` runs the C++ brute force on
  all 15 (regime, t) points over the first <= 100 queries and requires its recall vs the Python GT to
  be 1.0 for every query and `|S|` to match; any mismatch fails. The official SIFT GT is also checked
  (`--regime official`, sift1m, recall >= 0.999 by distance).
- Distances are float32 in C++; SIFT coordinates are integers so float32 is exact and matching by
  distance is exact. (Real-valued data would need `rel_tol`.)

## 4. Metrics
- **recall@10** (`eval::recall_at_k`): with `thr = gt_dist[min(10,|S|) - 1]`,
  `recall = min(hits, min(10,|S|)) / min(10,|S|)`, where `hits` = number of the first 10 returned
  results with distance <= thr. So ties are matched by distance, not id, and when |S| < 10 the
  denominator is |S| (the "padding" case: padded GT entries are never required). If |S| = 0 recall is 1.
  Averaged over queries. VectorForge divides by K; this project by min(K,|S|); identical when |S| >= K.
  Note: the function trusts that returned items pass the filter and are distinct (it checks only distance).
- **QPS** = queries / sum of per-query search wall time, single thread, `steady_clock`.
- **Mean distance computations** per query (`SearchStats::dist_comps` summed / queries); shows that
  strategy cost differences are algorithmic.
- **Budget-hit rate** = fraction of queries where the permissive traversal stopped on its distance budget.
- **Fallback rate** = fraction of queries where Post / Strict / Permissive returned fewer than
  min(k,|S|) results and the search fell back to Pre.
- Reported separately from query time: index build time and peak RSS (`graph_diag`,
  `results/scaling/scaling.md`), and the filter-mask to bitmap time (`filter_ms`, not part of QPS).

## 5. Parameters
- Index (same for every strategy, loaded from one build): M = 16, M0 = 2M = 32, efC = 200, level
  seed 42 (stateless hash levels), sequential insertion.
- Search: k = 10, `ef` swept over {16, 32, 64, 128, 256, 512} in the final runs.
- Post-filter: `ef' = min(2048, max(ef, alpha*k/s))`, s = |S|/N, alpha = 2.0 (not swept).
- Permissive traversal: at most 2|S| distance computations when requested directly, |S|/2 when the planner
  picks it; hitting the budget falls back to Pre.
- Trade-off suite: SIFT100k, M in {8,16,32} x efC in {100,200,400}, ef swept.
- Compare strategies at equal recall: per (strategy, regime, t), the best QPS among ef values with
  recall@10 >= 0.90 / 0.95 / 0.99, and the Pareto frontier.
- Planner v2 rules were calibrated on the SIFT100k sweep (`results/day13/`) and then evaluated on SIFT1M
  (`results/final/2026-12-20/`). The vectors differ, but both use the same first 1,000 SIFT queries, so
  this is not a held-out query set. The arXiv run (`results/arxiv/`) uses different data and queries.

## 6. Measurement protocol
Final SIFT runs (`scripts/final_bench.sh`, 2026-12-21, commit eb15cb5):
- One index per dataset, built once, saved as a snapshot and loaded by every strategy.
- 1,000 queries per point; one untimed warm-up pass per point (not for brute force); **3 timed repetitions**,
  median reported with min-max, spread > 5 % flagged (`summary.csv`, `summary.md`).
- One thread pinned to core 2 (`taskset -c 2`), load average 0.04 at the start.
- Timed: the whole search call, including the planner and the bitmap to bitset conversion that the graph
  strategies need. Not timed: turning the attribute mask into a Roaring bitmap (`filter_ms`).
- Each JSON records commit, dirty flag, host, CPU, compiler and flags, SIMD level, date and all parameters.

The arXiv run is one pass per filter without warm-up, pinned to core 2 (`results/arxiv/2026-12-26_d100k.md`).

## 7. Hardware table
| Item | Value |
|---|---|
| Machine | B's laptop, Windows + WSL2 (kernel 6.6.87.1-microsoft-standard-WSL2) |
| OS | Ubuntu 24.04.3 LTS |
| CPU | 13th Gen Intel Core i9-13900H, 10 cores (P+E) / 20 threads, 1 NUMA node |
| SIMD | AVX2, FMA, SSE4.2 (no AVX-512) |
| RAM | 7.6 GiB visible to WSL |
| Disk | ext4 on WSL virtual disk |
| Compiler | GCC 13.3.0 (clang 18.1.3 also installed) |
| Build | CMake preset `release`: RelWithDebInfo `-O3 -g -fno-omit-frame-pointer -DNDEBUG` |
| GPU | none (ground truth on CPU, or a GPU machine) |
| Pinned core | 2 |
| Power | plugged in |
| Run date / commit | 2026-12-21 / eb15cb5 |

(Template for another machine: same rows. Source: `docs/env/B-laptop.md`, `scripts/env_report.sh`.)

## 8. Threats to validity
- **WSL2**: no hardware counters (`perf_event_paranoid = 2`, no perf), so IPC / cache-miss claims
  cannot be backed by counters; use distance counts and wall time. Virtualised timers and a Windows
  scheduler under us add noise.
- **Laptop thermal and power noise**: boost clocks and E-core scheduling vary; repetitions and
  median reduce but do not remove this; heterogeneous P/E cores make pinning essential.
- **Single machine, 7.6 GB RAM**: SIFT1M runs are near the memory limit; results may not transfer to
  other CPUs or memory systems.
- **Synthetic attributes**: `sel` is uniform random (independent of the vectors); cluster regimes are
  built from k-means, so correlation structure is artificial and tied to k = 1000.
- The strategy comparison uses SIFT only (integer-valued, many distance ties). The arXiv run covers
  real-valued 384-d vectors, but only the planner and the exact scan.
- Ground truth candidate step uses float32 matmul top-(k+50); exact final ranking is only over those
  candidates (a pathological >50-way near-tie could in theory miss a true neighbour).

## 9. How each chart and table is produced
Charts are drawn from results files only; no hand-edited numbers.

| Chart or table | Produced by |
|---|---|
| QPS vs selectivity and Pareto charts, `summary.csv`, `summary.md` | `scripts/final_bench.sh`, then `scripts/aggregate_results.py` (`--charts-only` redraws from `summary.csv`) |
| Gate 0 | `bench_filtered --gate0` |
| Scaling 1k-1M | `scripts/bench_scaling.sh`, `scripts/plot_scaling.py` |
| M / efC trade-off (SIFT100k) | `scripts/param_sweep.sh`, `scripts/plot_param_sweep.py` |
| hnswlib reference | `scripts/hnswlib_ref.py` |
| Percolation / component counts | `graph_diag --components` |
| arXiv paper search | `scripts/arxiv/`, `paper_search --eval` |

## Differences from the plan
1. 1,000 queries per point instead of 10,000, and 3 repetitions instead of 5.
2. A laptop under WSL2 instead of an exclusive cluster node: no NUMA study, no thread scaling beyond 8
   threads, no GPU brute-force reference line. Gate 3 later reproduced the recall on a cluster node.
3. The Post over-fetch factor alpha was not swept, and p50/p99 latency is not in the strategy comparison
   (p99 is reported for thread scaling).
4. GIST (960-d) was not run. The 960-d kernel speeds come from micro-benchmarks on synthetic vectors.
5. `recall_at_k` compares distances only; `eval::check_results` separately counts returned ids that fail the
   filter or repeat (`invalid_ids`, `duplicate_ids` in the JSON).
