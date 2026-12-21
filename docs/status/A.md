# Status — Person A (index & query)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 19 (roadmap day; see docs/PLAN.md)
**Gate status:** Gates 0–3 all PASS (Gate 3 reproduced 2026-12-21)

## Now
Days 0–18 engineering DONE (2026-12-21). Gates 0–3 PASS. README, results, DESIGN/FR table/interview prep/CHANGELOG refreshed with final numbers. Handoff for a new agent session: docs/agent/HANDOFF.md.

## Next
- Paper-search demo (last missing VectorForge item): human downloads arXiv metadata, runs docs/arxiv_dataset.md; agent then tests tools/paper_search end to end.
- Small cleanups: CLI `stats` vector counts; paper_search prints chosen strategy; metric in WAL-only DBs; chart colour consistency.
- Day 19–20 (human): demo video (docs/DEMO_VIDEO.md), teach-back, mock interviews (docs/INTERVIEW_PREP.md), v1.0 tag, VectorForge submission (deadline 2027-01-20). Optional: Gate 3 on A's machine from a fresh clone.

## Day checklist
- [x] Gate 3 REPRODUCED (2026-12-21): recall Δ 0.0000 on all 6 reference points, QPS within ±16 %
- [x] Day 13 sweep SIFT100k (results/day13): 5 strategies × indep/corr/anti × 5 s. Anti breaks traversal (permissive 30k DCs at s=10% vs Pre 10k); corr keeps strict connected (0.996 @ 7451 QPS at s=10%, 4× Pre)
- [x] Planner v1 found wrong 3.9×/2.5×/8–10× (indep 10%, corr 1%, anti 1–10%) + per-query d̄ sampling → planner v2 (local zero-DC probe, cached d̄, Pre cutoff 6·ef·d̄ calibrated: scan ≈3.5× cheaper per vector than graph DCs); permissive budget |S|/2. Re-measured: v2 within 1.25× of the best fixed strategy at all 15 points, recall ≥ 0.993 (v1: up to 10.6× slower) — results/day13/planner_v2.md
- [x] Threads (SIFT100k, ef=100): 1/2/4/8 → 11.0k/21.4k/36.5k/46.0k QPS (4.2× at 8; i9 P+E cores); p99 159→282 µs
- [x] Param sweep SIFT100k (results/param_sweep/param_sweep.md; run 2-way parallel → QPS ±10 %, compare by mean DC): M=16/efC=200 is the sweet spot (0.9958 @ef=100, 1410 DC); efC 200→400 ≈ 2× build for ≤ +0.003 recall; M=32 only wins at ≥ 0.999
- [x] Scaling (results/scaling/scaling.md): N=1k/10k/100k/1M build 0/0.8/18.8/328 s, RSS 5/15/117/1139 MiB, recall@10 @ef=100 1.000/0.9995/0.9958/0.9810. SIFT1M 0.981 confirmed on the Day 8 snapshot (same graph, current search: 0.9810, 1789 DC); the Day 5 "0.952" log came from the stale simple-selection binary (fewer DCs: 1656, same pattern as at 100k)
- [x] Day 9 sweep (SIFT100k, 1000 q): knee as predicted (d̄=19.75, 1/d̄=5%). indep: s=10% one giant component (largest 0.81, reach 0.52–0.74) → strict recall 0.589; s=1% fragmented (894 comps) → strict falls back; s=50% giant 0.9995 → strict 0.964. corr: pass_deg 4.6–12.7 ≫ d̄·s, strict ≥ 0.993 at all s. results/day09_*.json + day09_summary.md (laptop)
- [x] Day 11 SIMD end to end (SIFT100k efC=200): build 20.95 → 13.89 s (1.51×), QPS @ef=100 7354 → 9612 (1.31×), recall identical
- [x] Gate 2 (automated) PASS on SIFT100k (2026-12-20, after the budget-hit ⇒ Pre fallback fix: permissive s=1% 0.771 → 1.000); C2–C4 reopen identical, snapshot-only open 0.21 s
- [x] Day 7: VecDB v0 (db.cc, pimpl): Open = ReplayWal + new segment at last+1; Insert/Remove = lock → validate → WAL → apply; poison on WAL I/O error or apply failure; one mutex (Day 13: shared_mutex); Strategy ignored in v0
- [x] Day 7 tests: basics, Gate 1 scaled (20k×16, reopen without checkpoint → identical ids/order/dists, also filtered), torn tail, poison + recovery, restart twice
- [x] Gate 1 PASS on SIFT100k (2026-12-20): 100k inserts 31.5 s (sync=none), reopen+replay 34.6 s, WAL 53.7 MiB, 1000 queries identical
- [x] Day 8: HnswIndex::search honours FilterMode + max_dist_comps (strict: never visits failing nodes except the entry; permissive: explores all, collects passing); src/query/strategies.h search_filtered(Pre/Post/Strict/Permissive), fallback to Pre if < min(k,|S|); SearchStats::fallback
- [x] Day 8 tests: s=100% all = unfiltered top-10; Pre = brute at 0.1–50%; 7-match filter → 7; permissive budget_hit; strict never returns failing nodes. Synthetic note: strict recall 0.35 at s=10% (islands — Day 9 percolation), ≥ 0.9 at 30%
- [x] SIFT100k indep t=1 permissive: budget_hit 1.00, fallback 1.00, recall 1.0, 14k QPS
- [x] Day 9 A: graph_diag --components (union-find, reach); synthetic knee at s·d̄≈1 (Sonnet, reviewed) — SIFT100k sweep: scripts/sweep_day09.sh (human)
- [x] Day 10 A: AVX2+FMA kernels L2/dot/cosine, rel err ≤ 1.3e-6; 9–10× scalar at d=128/960 (dispatch Day 11)
- Earlier: Day 5 SIFT100k efC=200 = hnswlib (0.9958 @100, d̄0 19.75); SIFT1M 0.981 @ef=100

## Blockers / open questions
- No cluster access (A and B). Frozen headers were written by Claude — A should confirm or request changes before Day 3.

## Log (newest first, max 8)
- 2026-12-21 day17: Gate 3 REPRODUCED; docs refreshed; handoff written
- 2026-12-21 day16: final benchmarks + README; fixes found by them: O(|S|) per-query bitset (up to 25× on SIFT1M), planner probe cost
- 2026-12-20 days 10–18: 44 parallel subagent branches + integration (prefetch, SIMD dispatch, planner v1/v2, deletes, compaction, locking, CLI, C API, fuzz, docs)
- 2026-12-20 day08: filter strategies + budget (Sonnet subagent, reviewed)
- 2026-12-20 day07: VecDB v0 + Gate 1 test + tools/gate1 (Sonnet subagent, reviewed; poison fix)
- 2026-12-20 day06: WalReader + ReplayWal + reader-rule tests (by Claude for B)
- 2026-12-20 day05: DONE — SIFT100k efC=200 matches hnswlib (0.9958 @100, d̄0 19.75)
- 2026-12-20 day05: heuristic selection (connect + shrink), graph_diag results JSON (by Claude for B)
