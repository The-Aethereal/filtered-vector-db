# Status — Person A (index & query)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 3 (roadmap day; see docs/PLAN.md)
**Gate status:** Gate 0 PASS (2026-12-20, sift100k)

## Now
Day 2 · A — code done (by Claude for B): BruteForce, recall@k (ties by distance), bench_filtered skeleton (JSON results, --gate0, --regime official). **A: review the Day 1–2 commits**, esp. the frozen headers.

## Next
- Human: real-data checks (see B.md Next). Then Day 3 · A — HNSW layout, stateless levels, search_layer.

## Day checklist
- [x] Day 1 skeleton + CI (green on GitHub)
- [x] BruteForce (heap top-k, ties by NodeId) + tests
- [x] recall@k = hits by distance / min(k, |S|) + tests
- [x] bench_filtered: run info (commit, dirty, host, CPU, build) + per-point recall/QPS/DC/|S| → results/*.json
- [x] ↔ Interfaces frozen: hnsw.h, filter.h, metadata_store.h, env.h, wal.h, snapshot.h, db.h (stubs compile; skipped tests mark the day each is implemented)
- [x] Gate 0 on synthetic data (20k×32, 200 queries, 15 filters): PASS
- [x] Real data: official SIFT1M GT match on 1,000 queries = 1.0000
- [x] Real data: Gate 0 on sift100k — PASS (15/15 filters, recall 1.0, |S| matches)

## Blockers / open questions
- No cluster access (A and B). Frozen headers were written by Claude — A should confirm or request changes before Day 3.

## Log (newest first, max 8)
- 2026-12-20 day02: DONE — Gate 0 PASS on sift100k; official SIFT1M match 1.0000
- 2026-12-20 day02: brute force, recall, bench_filtered, frozen interface stubs, Gate 0 synthetic PASS (by Claude for B)
- 2026-12-20 day01: skeleton, presets, deps, CI, smoke tests (by Claude for B; 8 tests pass on gcc debug/asan/release + clang)
- 2026-12-20 day00: agent kit added (AGENTS.md, status files, roadmap split, check/pack scripts)
