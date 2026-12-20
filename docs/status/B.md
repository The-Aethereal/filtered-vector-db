# Status — Person B (storage, cluster & data)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 4 (roadmap day; see docs/PLAN.md)
**Gate status:** Gate 0 PASS (2026-12-20, sift100k)

## Now
Day 3 · B — done: MetadataStore (columns + map<value, Roaring>), filter AST eval (Not vs live, inclusive Range).

## Next
- Day 4 · B — WAL spec (docs/wal_format.md), Env, PosixEnv, RecordingEnv.
- Human (optional, when free): sift1m data scripts (see Day 2 note), needed by Day 13.

## Day checklist
- [x] Schema, MetadataStore columns + sorted inverted bitmaps (written by Sonnet, reviewed)
- [x] eval(): Eq / In (fastunion) / Range (inclusive, fastunion) / And / Or / Not (vs live); unknown attr -> empty
- [x] Differential test: 200 random predicates vs naive column scan (1M rows release, 200k debug) — pass
- [x] bm_bitmap: 10%-Eq 6 µs (< 1 ms), In over 100 clusters 121 µs (< 2 ms)
- [x] Day 2 leftovers: sift1m data scripts — still optional, needed Day 13

## Blockers / open questions
- No cluster access for A or B yet. Use the substitutes in docs/PLAN.md § Local-first.

## Log (newest first, max 8)
- 2026-12-20 day03: MetadataStore + filter eval + differential test + benchmarks
- 2026-12-20 day02: DONE — Gate 0 PASS on sift100k; official SIFT1M match 1.0000
- 2026-12-20 day02: data contract + data scripts; Gate 0 synthetic PASS
- 2026-12-20 day01: repo restructured to root; laptop env report added; test_vecs wired into the build
- 2026-12-20 day01: env_report.sh, fetch_sift.sh, io/vecs.h reader + tests; PLAN/ADR updated for no cluster access (A and B)
- 2026-12-20 day00: agent kit added (AGENTS.md, status files, roadmap split, check/pack scripts)
