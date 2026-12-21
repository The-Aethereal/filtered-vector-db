# Checklist: everything `final-outputs.md` demands

Status after Day 17 (Gate 3 reproduced, 2026-12-21). Legend: [x] done, [~] partial / pending a human step,
[ ] not started. Numbers: `README.md`, `results/final/2026-12-20/summary.md`, `docs/GATES.md`.

## README (11 sections)

- [x] 1. Title, one-sentence pitch. [ ] demo-video link (placeholder in README; video not recorded)
- [x] 2. Headline chart (`results/final/2026-12-20/qps_vs_selectivity_sift1m_r0.95.png`) with reading
- [x] 3. Quickstart (clone, `cmake --preset release`, `scripts/fetch_sift.sh`, `bench_filtered`) plus CLI example. [~] "someone else follows it" check pending (Gate 3 on a second machine)
- [x] 4. FR1–FR10 table (`docs/FR_TABLE.md`, linked from README)
- [x] 5. Architecture: module list, write path, recovery path
- [x] 6. Durability guarantees with measured claims (500 + 20 kill -9 runs, 1,000 × 2 power-loss runs)
- [x] 7. Benchmark methodology and hardware table
- [x] 8. Results and findings: main chart, per-regime tables, percolation table, SIMD, threads, 1k–1M table, M/efC sweep, surprises. [ ] paper-search demo result (needs arXiv data)
- [x] 9. Design decisions (`docs/adr/`)
- [x] 10. Limitations and next steps
- [~] 11. References: check the README list before freezing

## Requirements and constraints

- [x] FR1–FR9 traceability done; FR10 code done, data pending (`docs/FR_TABLE.md`)
- [x] Engine uses no FAISS/hnswlib/Annoy/Milvus/ChromaDB/Pinecone (hnswlib only in `scripts/hnswlib_ref.py`; **re-grep at freeze**)
- [x] Tests named in the FR table exist, including `test_distance.cc`. [ ] No CLI subprocess tests (known gap)

## DESIGN.md

- [x] `docs/DESIGN.md`: architecture, algorithms, planner v2, durability, concurrency, limitations, results pointer

## Benchmark methodology

- [x] One index (M=16, M0=32, efC=200, seed 42) per dataset, loaded from one snapshot
- [x] Same 1,000 queries per point and regime, never inserted (the roadmap said 10k; we used 1,000)
- [x] Equal-recall comparison: ef sweep {16..512}, best QPS at recall ≥ 0.90 / 0.95 / 0.99
- [x] Planner v2 calibrated on the SIFT100k Day 13 sweep, evaluated on SIFT1M (`results/day13/planner_v2.md`)
- [x] Exact filtered ground truth verified vs C++ brute force (Gate 0 PASS; official SIFT1M GT match 1.0000)
- [x] Pinned core recorded; warm-up; 3 repetitions, median, spread flagged > 5 %
- [x] Distance computations per query recorded next to QPS; filter-mask time reported outside QPS
- [x] Results JSON with commit and parameters under `results/final/2026-12-20/`
- [x] Build time and memory reported separately (`results/scaling/scaling.md`)
- [x] Scaling suite N = 1k / 10k / 100k / 1M; speedup at recall ≥ 0.90 / 0.95
- [x] SIFT100k sweep over M and efC (`results/param_sweep/param_sweep.md`)
- [~] Reference lines: hnswlib recall identical at SIFT100k; brute force reference done. Whole-node `numactl` run and cluster GPU reference not done (no cluster access; laptop only, see ADR 0001)

## Charts and figures

- [x] Headline figure and per-regime QPS-vs-selectivity plots (SIFT100k and SIFT1M, recall 0.9 / 0.95), Pareto plots
- [x] Correlated and anti-correlated regimes
- [x] Percolation table (components, directed reachability) from `graph_diag --components`
- [x] SIMD speedup numbers, thread-scaling numbers (tables in README)
- [x] 1k / 10k / 100k / 1M table; M / efC trade-off

## Other deliverables

- [~] `scripts/arxiv/` pipeline and `tools/paper_search.cc` done; [ ] arXiv data download, embedding and demo run
- [ ] Demo video (script in `docs/DEMO_VIDEO.md`); public link
- [ ] Resume bullets with measured numbers
- [~] Interview prep written (`docs/INTERVIEW_PREP.md`); [ ] mock interviews, teach-back
- [x] Durability write-up (`docs/DURABILITY.md`) and crash testing
- [ ] Code freeze, v1.0 tag, VectorForge submission (deadline 20 Jan 2027)
- [x] Optional: C API + ctypes Python binding, NEON kernels (untested on real ARM hardware **(uncertain)**)
