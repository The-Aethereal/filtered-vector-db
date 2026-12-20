# Status — Person A (index & query)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 7 (roadmap day; see docs/PLAN.md)
**Gate status:** Gate 0 PASS (2026-12-20, sift100k)

## Now
Day 6 · A (crossover) — DONE (by Claude for B): WalReader (reader rule) + ReplayWal.

## Next
- Human: SIFT1M build running on the laptop → send results/sift1m_build.log.
- Day 7 ↔ — VecDB v0: wire ReplayWal's apply into index + metadata on Open; Gate 1.

## Day checklist
- [x] WalReader::Open validates the whole segment (rules 1–4, tail ≤ 9+MAX non-zero bytes, scan for a later valid record); corruption → Open fails with the offset
- [x] ReplayWal: segments in LSN order, header lsn == file name, no gaps (from ≤ after_lsn+1), torn tail only in newest → truncate; torn-header newest segment → deleted
- [x] Tests (13, ASan): truncation at every byte of the last 3 of 50 records; every bit of record 5's and record 49's payload_len → Corruption; bad last record + 4 KiB zeros → TornTail; bad then valid → Corruption; CRC-valid wrong lsn → Corruption; older-segment torn tail → Corruption; lsn gap; apply error stops replay
- [x] Mutation check: disabling the later-valid-record scan fails the record-49 test
- Day 5: SIFT100k efC=200 = hnswlib (0.9958 @100, 0.9999 @400, d̄0 19.75); build 41.5 s, RSS 118 MiB

## Blockers / open questions
- No cluster access (A and B). Frozen headers were written by Claude — A should confirm or request changes before Day 3.

## Log (newest first, max 8)
- 2026-12-20 day06: WalReader + ReplayWal + reader-rule tests (by Claude for B)
- 2026-12-20 day05: DONE — SIFT100k efC=200 matches hnswlib (0.9958 @100, d̄0 19.75)
- 2026-12-20 day05: heuristic selection (connect + shrink), graph_diag results JSON (by Claude for B)
- 2026-12-20 day04: WAL spec reviewed + approved (kMaxAttrs=16 format constant; CRC-valid invalid record = corruption) (by Claude for A)
- 2026-12-20 day04: DONE — SIFT100k recall@10 0.9861 @ef=100; hnswlib_ref.py added
- 2026-12-20 day04: HNSW insert (simple selection), back-links + shrink, graph_diag (by Claude for B)
- 2026-12-20 day03: HNSW layout, levels, visited pool, search_layer + tests (by Claude for B)
- 2026-12-20 day02: DONE — Gate 0 PASS on sift100k; official SIFT1M match 1.0000
