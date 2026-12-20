# Status — Person A (index & query)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 5 (code done; SIFT runs pending) (roadmap day; see docs/PLAN.md)
**Gate status:** Gate 0 PASS (2026-12-20, sift100k)

## Now
Day 5 · A — code done (by Claude for B): heuristic selection (Alg. 4) for connect AND shrink; graph_diag writes results JSON (build s, peak RSS, degrees, recall per ef).

## Next
- Human (B's laptop): SIFT100k efC=200 runs of graph_diag + hnswlib_ref (Done-when), then the SIFT1M build (local-first: laptop, no sbatch).
- Day 6 · A (crossover) — WalReader + replay, per docs/wal_format.md.

## Day checklist
- [x] select_heuristic (hnswlib-style, no extend/keepPruned; ≤ m candidates → keep all); used in connect and in shrink
- [x] Tests: 1-D line keeps only adjacent points; 50-cluster data recall 1.0 (simple selection: 0.87 plateau); Gaussian 0.984
- [x] Synthetic 20k×32 vs hnswlib: d̄0 19.71 vs 19.83, recall@10 @ef=100 0.969 vs 0.967
- [x] scripts/hnswlib_ref.py (Day 4)
- [x] Build time + peak RSS in results JSON (graph_diag, real datasets always)
- [ ] SIFT100k (M=16, efC=200): recall@10 ≥ 0.97 @ef=100, ≥ 0.995 @ef=400, within 0.02 of hnswlib (human run)
- [ ] First SIFT1M build (laptop, background; replaces the overnight sbatch)
- Day 4 reference (simple selection, efC=100): SIFT100k recall 0.9861 @100, d̄0 24.96; hnswlib d̄0 17.84, 0.9944 @100

## Blockers / open questions
- No cluster access (A and B). Frozen headers were written by Claude — A should confirm or request changes before Day 3.

## Log (newest first, max 8)
- 2026-12-20 day05: heuristic selection (connect + shrink), graph_diag results JSON (by Claude for B)
- 2026-12-20 day04: WAL spec reviewed + approved (kMaxAttrs=16 format constant; CRC-valid invalid record = corruption) (by Claude for A)
- 2026-12-20 day04: DONE — SIFT100k recall@10 0.9861 @ef=100; hnswlib_ref.py added
- 2026-12-20 day04: HNSW insert (simple selection), back-links + shrink, graph_diag (by Claude for B)
- 2026-12-20 day03: HNSW layout, levels, visited pool, search_layer + tests (by Claude for B)
- 2026-12-20 day02: DONE — Gate 0 PASS on sift100k; official SIFT1M match 1.0000
- 2026-12-20 day02: brute force, recall, bench_filtered, frozen interface stubs, Gate 0 synthetic PASS (by Claude for B)
- 2026-12-20 day01: skeleton, presets, deps, CI, smoke tests (by Claude for B; 8 tests pass on gcc debug/asan/release + clang)
