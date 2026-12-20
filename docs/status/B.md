# Status — Person B (storage, cluster & data)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 4 (done, spec review pending) → 5 (roadmap day; see docs/PLAN.md)
**Gate status:** Gate 0 PASS (2026-12-20, sift100k)

## Now
Day 4 · B — done: docs/wal_format.md (pending A's review), Env → PosixEnv, RecordingEnv, tests.

## Next
- A: review and approve docs/wal_format.md (Done-when for Day 4 · B).
- Day 5 · B — WAL writer (must reproduce the worked-example bytes in wal_format.md §7).
- Human (optional, when free): sift1m data scripts (see Day 2 note), needed by Day 13.

## Day checklist
- [x] docs/wal_format.md: header, record layout, CRC32C coverage, reader rule, worked hex example
- [x] PosixEnv (posix_env.h: NewPosixEnv): Append loops on short writes, Read loops to full/EOF (≤ 1 GiB per read()), fsync never retried, F_FULLFSYNC on macOS; ENOENT → NotFound
- [x] RecordingEnv: logs every Env + file call in order (mutex-guarded); PosixEnv/RecordingEnv written by Sonnet, reviewed
- [x] Tests (test_env.cc): write+sync+reopen, append, rename over existing, SyncDir, truncate/list/remove, 1 GiB stream into a 64 MiB buffer (1.8 s debug), RecordingEnv order
- [ ] A approves the spec

## Blockers / open questions
- No cluster access for A or B yet. Use the substitutes in docs/PLAN.md § Local-first.

## Log (newest first, max 8)
- 2026-12-20 day04: WAL spec, PosixEnv, RecordingEnv + tests
- 2026-12-20 day03: MetadataStore + filter eval + differential test + benchmarks
- 2026-12-20 day02: DONE — Gate 0 PASS on sift100k; official SIFT1M match 1.0000
- 2026-12-20 day02: data contract + data scripts; Gate 0 synthetic PASS
- 2026-12-20 day01: repo restructured to root; laptop env report added; test_vecs wired into the build
- 2026-12-20 day01: env_report.sh, fetch_sift.sh, io/vecs.h reader + tests; PLAN/ADR updated for no cluster access (A and B)
- 2026-12-20 day00: agent kit added (AGENTS.md, status files, roadmap split, check/pack scripts)
