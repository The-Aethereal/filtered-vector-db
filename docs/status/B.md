# Status — Person B (storage, cluster & data)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 20 (roadmap day; see docs/PLAN.md)
**Gate status:** Gates 0–3 all PASS (Gate 3 reproduced 2026-12-21; second machine 2026-12-26)

## Now
v1.1 is finished on the branch `v1.1`; its pull request to `main` waits for the human. v1.0.1 stays the contest entry until then.
What was done and the known problems: docs/V1_1_PLAN.md.

## Next
- Human: decide whether v1.1 replaces v1.0.1 as the contest entry; VectorForge submission (deadline 2027-01-20).

## Day checklist
- [x] Gate 3 REPRODUCED (2026-12-21): recall Δ 0.0000 on all 6 reference points, QPS within ±16 %
- [x] Sync cost (WSL2 ext4, dim 128, 5k inserts): EveryRecord 449 ops/s (p50 1.6 ms), EveryN(32) 8,184, None 15,069 ops/s
- [x] Day 10 B Done-when (laptop): kill -9 500 + 20 @dim128, 0 lost / 0 phantom, 37 kills inside Checkpoint; power-loss 1000 × 2 policies, 0 violations — PASS (docs/DURABILITY.md)
- [x] SectionWriter/Reader: header + section table + table CRC, per-section CRC; commit = snap.tmp → Sync → Close → Rename → SyncDir; reads stream into the caller's buffer (one SequentialFile, in-order; reopen for backwards)
- [x] HnswIndex::save/load (+ load(reader, DistFn)); vectors read straight into the aligned buffer; capacity reserved so Insert after load doesn't reallocate
- [x] MetadataStore::save/load (Roaring portable format, size checked with serializedSizeInBytesSafe first)
- [x] Tests: save(load(f)) byte-identical (index + metadata), corruption detection, RecordingEnv commit order, FaultEnv power loss, insert after load = insert into original
- [x] SIFT1M snapshot 627 MiB: save 2.5 s; load 1.62 s, peak RSS 658 MiB (1.05× file) — PASS; SIFT1M build efC=200 785 s, RSS 1139 MiB, d̄0 21.11
- [x] Day 9 B: Checkpoint + retention (2 snapshots) + recovery fallback (.bad rename) — 13 tests (Sonnet, reviewed)
- Day 6: FaultInjectionEnv; profiling (perf: l2 80 %, search_layer 18 %; no HW counters on WSL2); SIFT1M 0.981 @ef=100 (early 0.952 log = stale simple-selection binary)

## Blockers / open questions
- None.

## Log (newest first, max 8)
- 2026-12-29 v1.1: engine-owned settings, non-blocking checkpoint and compaction, planner v3, paper search site, test purge (docs/V1_1_PLAN.md)
- 2026-12-26 day20: v1.0.1: settings/NaN/schema validation, Compact keeps unset attributes, Python filters, Docker
- 2026-12-26 day20: Gate 3 PASS on Prajna (recall Δ 0.0000), docs/cluster.md, v1.0
- 2026-12-26 day19: WAL header v2 with metric, stats counts, CLI smoke test, 1.0.0 (f970e2b); arXiv pipeline fixed and run; demo recorded
- 2026-12-21 day17: Gate 3 REPRODUCED; docs refreshed; handoff written
- 2026-12-21 day16: final benchmarks + README; fixes found by them: O(|S|) per-query bitset (up to 25× on SIFT1M), planner probe cost
- 2026-12-20 days 10–18 (B side) via parallel subagents + integration; 213 tests green
- 2026-12-20 day08: snapshots + save/load (Sonnet subagent, reviewed)
