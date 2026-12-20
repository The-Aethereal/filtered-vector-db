# Status — Person A (index & query)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 4 (roadmap day; see docs/PLAN.md)
**Gate status:** Gate 0 PASS (2026-12-20, sift100k)

## Now
Day 3 · A — done (by Claude for B): flat level-0 layout, stateless hash levels, visited pool, search_layer.

## Next
- Day 4 · A — insert with simple selection, back-links + shrink, graph_diag; SIFT100k recall@10 ≥ 0.90 at ef=100.

## Day checklist
- [x] Layout: level 0 = one uint32 array, stride 1+M0, zero-filled; upper levels per node (1+M per level); vectors 64-byte aligned
- [x] Level = floor(-ln(u)·mL), u = ((splitmix64(seed^node) >> 11) + 1)·2^-53 ∈ (0,1]; capped at 16
- [x] Visited pool: epoch-stamped array, one list per search (pool behind a mutex)
- [x] search_layer: candidate min-heap + result max-heap, stop rule, ties by (dist, NodeId)
- [x] Tests: 20×20 grid exact top-10 from 4 queries; levels deterministic; histogram ratio ≈ 1/M; hash extremes finite
- [x] Added to the frozen hnsw.h (additions only): add_node, set_neighbors, set_entry_point, search_layer, max_degree

## Blockers / open questions
- No cluster access (A and B). Frozen headers were written by Claude — A should confirm or request changes before Day 3.

## Log (newest first, max 8)
- 2026-12-20 day03: HNSW layout, levels, visited pool, search_layer + tests (by Claude for B)
- 2026-12-20 day02: DONE — Gate 0 PASS on sift100k; official SIFT1M match 1.0000
- 2026-12-20 day02: brute force, recall, bench_filtered, frozen interface stubs, Gate 0 synthetic PASS (by Claude for B)
- 2026-12-20 day01: skeleton, presets, deps, CI, smoke tests (by Claude for B; 8 tests pass on gcc debug/asan/release + clang)
- 2026-12-20 day00: agent kit added (AGENTS.md, status files, roadmap split, check/pack scripts)
