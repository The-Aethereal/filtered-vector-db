# Status — Person B (storage, cluster & data)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 9 (roadmap day; see docs/PLAN.md)
**Gate status:** Gate 0 PASS (2026-12-20, sift100k)

## Now
Day 8 · B — code done (Sonnet subagent, reviewed): snapshots (docs/snapshot_format.md), HnswIndex + MetadataStore save/load.

## Next
- Integration of the parallel branches (crash harness, power-loss loop, compaction, concurrency…), then real-data runs.

## Day checklist
- [x] SectionWriter/Reader: header + section table + table CRC, per-section CRC; commit = snap.tmp → Sync → Close → Rename → SyncDir; reads stream into the caller's buffer (one SequentialFile, in-order; reopen for backwards)
- [x] HnswIndex::save/load (+ load(reader, DistFn)); vectors read straight into the aligned buffer; capacity reserved so Insert after load doesn't reallocate
- [x] MetadataStore::save/load (Roaring portable format, size checked with serializedSizeInBytesSafe first)
- [x] Tests: save(load(f)) byte-identical (index + metadata), corruption detection, RecordingEnv commit order, FaultEnv power loss, insert after load = insert into original
- [x] SIFT1M snapshot 627 MiB: save 2.5 s; load 1.62 s, peak RSS 658 MiB (1.05× file) — PASS; SIFT1M build efC=200 785 s, RSS 1139 MiB, d̄0 21.11
- [x] Day 9 B: Checkpoint + retention (2 snapshots) + recovery fallback (.bad rename) — 13 tests (Sonnet, reviewed)
- Day 6: FaultInjectionEnv; profiling (perf: l2 80 %, search_layer 18 %; no HW counters on WSL2); SIFT1M 0.952 @ef=100

## Blockers / open questions
- No cluster access for A or B yet. Use the substitutes in docs/PLAN.md § Local-first.

## Log (newest first, max 8)
- 2026-12-20 day08: snapshots + save/load (Sonnet subagent, reviewed)
- 2026-12-20 day06: FaultInjectionEnv + tests; profiling draft (callgrind)
- 2026-12-20 day05: CRC32C + WalWriter + tests
- 2026-12-20 day04: WAL spec, PosixEnv, RecordingEnv + tests
- 2026-12-20 day03: MetadataStore + filter eval + differential test + benchmarks
- 2026-12-20 day02: DONE — Gate 0 PASS on sift100k; official SIFT1M match 1.0000
- 2026-12-20 day02: data contract + data scripts; Gate 0 synthetic PASS
- 2026-12-20 day01: repo restructured to root; laptop env report added; test_vecs wired into the build
