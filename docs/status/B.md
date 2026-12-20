# Status — Person B (storage, cluster & data)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 6 (roadmap day; see docs/PLAN.md)
**Gate status:** Gate 0 PASS (2026-12-20, sift100k)

## Now
Day 5 · B — done: table CRC32C (crc32c / crc32c_extend), WalWriter + SyncPolicy (written by Sonnet, reviewed).

## Next
- Day 6 · B — profiling + FaultInjectionEnv. (Day 6 · A, crossover: WalReader + replay.)
- Human (optional, when free): sift1m data scripts (see Day 2 note), needed by Day 13.

## Day checklist
- [x] crc32c("123456789") == 0xE3069283; extend over split input == one-shot (SSE4.2 bonus skipped)
- [x] WalWriter: 28-byte header → Sync → SyncDir before Create returns; one Append per record, field by field
- [x] EveryRecord / EveryN (kWalSyncEveryN = 32; acks = applied, not durable — wal.h) / None
- [x] Any Append/Sync error poisons forever, never retried; wrong lsn / bad record → InvalidArgument, no poison
- [x] Tests: §7 worked-example bytes; hand-annotated hexdump (CRCs from independent Python); 10k round trip via a test-local spec parser; RecordingEnv order (EveryRecord, header Sync → SyncDir, EveryN); Sync/Append failure poisons; bad dir fails
- wal.h additions (public, additive only): kMaxAttrs, kWalSyncEveryN, poisoned(), ~WalWriter()

## Blockers / open questions
- No cluster access for A or B yet. Use the substitutes in docs/PLAN.md § Local-first.

## Log (newest first, max 8)
- 2026-12-20 day05: CRC32C + WalWriter + tests
- 2026-12-20 day04: WAL spec, PosixEnv, RecordingEnv + tests
- 2026-12-20 day03: MetadataStore + filter eval + differential test + benchmarks
- 2026-12-20 day02: DONE — Gate 0 PASS on sift100k; official SIFT1M match 1.0000
- 2026-12-20 day02: data contract + data scripts; Gate 0 synthetic PASS
- 2026-12-20 day01: repo restructured to root; laptop env report added; test_vecs wired into the build
- 2026-12-20 day01: env_report.sh, fetch_sift.sh, io/vecs.h reader + tests; PLAN/ADR updated for no cluster access (A and B)
- 2026-12-20 day00: agent kit added (AGENTS.md, status files, roadmap split, check/pack scripts)
