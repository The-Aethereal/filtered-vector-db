# Benchmark methodology

How every number and chart in this project is produced. Definitions here were checked against the
code (`src/eval/recall.h`, `src/eval/filters.h`, `tools/bench_filtered.cc`, `scripts/ground_truth.py`,
`scripts/gen_attrs.py`, `scripts/kmeans.py`). Where the code does not yet do what the plan
(`docs/roadmap/final-outputs.md`) asks, this is marked **[not yet implemented]**; see
"Known gaps" at the end. Data file formats: `docs/data.md`.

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
- Reported separately from query time: index build time, memory (RSS / index bytes) **[not yet implemented in bench_filtered; build time is printed to stdout only]**.

## 5. Parameters
- Index (same for every strategy, loaded from one build): M = 16, M0 = 2M = 32, efC = 200, level
  seed 42 (stateless hash levels), sequential insertion.
- Search: k = 10, `ef` (sweep {10, 16, 24, 32, 48, 64, 96, 128, 192, 256, 384, 512}).
- Post-filter: `ef' = min(2048, max(ef, alpha*k/s))`, s = |S|/N, alpha default 2.0; sweep alpha in {1, 2, 4, 8}.
- Permissive traversal: `budget` = distance-computation cap, 0 means 2|S| (default).
- Trade-off suite: SIFT100k, M in {8,16,32} x efC in {100,200,400}, ef swept.
- Compare strategies at equal recall: keep the Pareto frontier per (strategy, t); headline bottom
  panel = best QPS with recall@10 >= 0.90. Planner parameters are fit on query half A, evaluated on half B.

## 6. Measurement protocol
Planned (final-outputs.md): warm-up pass over all queries, **5 timed repetitions**, report the median
with min-max bars, flag spread > 5%; one thread pinned to one core, no other jobs; p50/p99 latency;
filter-evaluation share reported separately; every results JSON records commit, dirty flag,
compiler + flags, CPU model, core count, pinned core, host, date, seeds, parameters.
Current `bench_filtered` records commit, dirty, host, cpu, build string, date and parameters, and does
**one** timed pass with no warm-up and no pinning **[see Known gaps]**.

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
| Pinned core | _fill per run (not yet recorded)_ |
| Power / thermal | _fill: plugged in, power plan, ambient_ |
| Run date / commit | _fill per results JSON_ |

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
- Single dataset (SIFT, integer-valued, many distance ties); no real-valued data.
- Ground truth candidate step uses float32 matmul top-(k+50); exact final ranking is only over those
  candidates (a pathological >50-way near-tie could in theory miss a true neighbour).

## 9. How each chart is produced
`plot.py` reads results JSON only; no hand-edited numbers. **[plot.py does not exist yet.]**

| Chart | Produced by | Input JSON |
|---|---|---|
| Headline (recall + best QPS at recall >= 0.90 vs selectivity, indep) | `bench_filtered --regime indep --t T --strategy S --ef E` for each strategy/T/ef, then `plot.py` | `results/*_indep.json` (`points[]`: recall, qps, mean_dc) |
| Corr / anti small multiples; per-query selectivity histogram | same with `--regime corr/anti` | `points[].mean_card`; per-query |S| from `gt/*_card.ivecs` |
| Budget-hit / fallback rates | same runs | `budget_hit_rate`, `fallback_rate` |
| Gate 0 table | `bench_filtered --gate0` | `results/*_gate0.json` |
| Unfiltered scaling table 1k-1M, speedup vs brute force | `bench_filtered` unfiltered runs **[not yet implemented]** | per-N JSON |
| M/efC trade-off (SIFT100k) | `bench_filtered --M --efc --ef` sweep | `params` + `points` |
| hnswlib reference | `scripts/hnswlib_ref.py` | its JSON |
| Percolation / component counts | `tools/graph_diag` | its output |

## Known gaps (code vs plan, found while writing)
1. `bench_filtered` has no `--alpha` or `--budget` flags; defaults alpha = 2.0, budget = 2|S| are used,
   so the alpha sweep cannot run.
2. No warm-up, no repetitions, no median/min-max, no pinning, no p50/p99 latency, no build-time/RSS in JSON.
3. For graph strategies the per-query bitmap is built from the mask **inside the timed region**; for
   brute force the mask is not timed. QPS is thus not comparable across these, and filter share is not separated.
4. JSON `run.simd` is hardcoded `"scalar"` although `detect_simd()` selects the kernel.
5. `recall_at_k` compares distances only; it does not verify returned ids pass the filter or are distinct.
6. No `plot.py` and no unfiltered-scaling mode yet.
7. `final-outputs.md` assumes a SLURM/A100 node; this machine is a laptop, so those rules are adapted here.
