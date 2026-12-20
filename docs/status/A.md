# Status — Person A (index & query)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 5 (roadmap day; see docs/PLAN.md)
**Gate status:** Gate 0 PASS (2026-12-20, sift100k)

## Now
Day 4 · A — done (by Claude for B): insert with simple selection, back-links + shrink (freed slots zeroed), entry-point update, graph_diag tool.

## Next
- Day 5 · A — heuristic selection (Alg. 4) for new nodes and for shrinking.

## Day checklist
- [x] insert: hash level, greedy descent (ef=1) above the node's level, search_layer(efC) per level, keep M nearest
- [x] Back-links; shrink to M (M0 on level 0) by distance to the neighbour, ties by NodeId; freed slots re-zeroed
- [x] Entry point + max_level updated when a node draws a higher level
- [x] Tests: invariants (caps, no self/dup links, zero padding, no isolated nodes), deterministic build, recall 0.9675 on 10k×32 Gaussian (≥ 0.95)
- [x] tools/graph_diag: level histogram, mean/min/max degree per level, recall@k vs brute force per ef
- [x] SIFT100k (M=16, efC=100): recall@10 0.9861 at ef=100 (0.9559 @50, 0.9954 @200); build 16 s; level-0 mean degree d̄ = 24.96 (simple selection)
- [x] scripts/hnswlib_ref.py (hnswlib approved). hnswlib SIFT100k reference: d̄0 17.84 (ours 24.96, simple selection), recall@10 0.9944 @ef=100 / 0.9742 @50 / 0.9992 @200, build 8.6 s. Day 5 target: d̄0 within a few % of 17.84 and recall ≈ hnswlib
- Note: on well-separated clusters simple selection plateaus at ~0.87 even at ef=1000 (no inter-cluster edges): use that as the Day 5 heuristic test.

## Blockers / open questions
- No cluster access (A and B). Frozen headers were written by Claude — A should confirm or request changes before Day 3.

## Log (newest first, max 8)
- 2026-12-20 day04: WAL spec reviewed + approved (kMaxAttrs=16 format constant; CRC-valid invalid record = corruption) (by Claude for A)
- 2026-12-20 day04: DONE — SIFT100k recall@10 0.9861 @ef=100; hnswlib_ref.py added
- 2026-12-20 day04: HNSW insert (simple selection), back-links + shrink, graph_diag (by Claude for B)
- 2026-12-20 day03: HNSW layout, levels, visited pool, search_layer + tests (by Claude for B)
- 2026-12-20 day02: DONE — Gate 0 PASS on sift100k; official SIFT1M match 1.0000
- 2026-12-20 day02: brute force, recall, bench_filtered, frozen interface stubs, Gate 0 synthetic PASS (by Claude for B)
- 2026-12-20 day01: skeleton, presets, deps, CI, smoke tests (by Claude for B; 8 tests pass on gcc debug/asan/release + clang)
- 2026-12-20 day00: agent kit added (AGENTS.md, status files, roadmap split, check/pack scripts)
