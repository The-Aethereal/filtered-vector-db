# Status — Person B (storage, cluster & data)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 6 (roadmap day; see docs/PLAN.md)
**Gate status:** Gate 0 PASS (2026-12-20, sift100k)

## Now
Day 6 · B — FaultInjectionEnv done (written by Sonnet, reviewed); profiling: callgrind draft in docs/profiling/day06.md, perf run on the laptop pending.

## Next
- Human (laptop, SIFT100k): perf stat + perf record → send output; then finish docs/profiling/day06.md §2 (IPC, top-5).
- Human: SIFT1M build log/JSON (Day 6 Done-when: recall@10 ≥ 0.95 at ef=100).
- Day 7 ↔ — VecDB v0 (Insert/Delete/Search + WAL + replay on Open), teach-back; Gate 1.

## Day checklist
- [x] FaultInjectionEnv (fault_env.h): per-file synced length; SimulatePowerLoss(seed, keep_unsynced_prefix) keeps synced + random contiguous prefix, reverts un-dirsynced create / rename / remove; FailSyncAfter / FailAppendAfter
- [x] Tests (12): unsynced appends vanish, synced stay; un-dirsynced rename reverts; failed Sync/Append poisons WalWriter, file = header + acked records after power loss
- [x] graph_diag --no-recall (profile build + search without brute-force GT)
- [x] Callgrind draft: l2_sq_scalar 90 % of instructions, heaps ~4 %
- [ ] perf stat / perf record on SIFT100k (IPC, cache misses, flame graph) — laptop
- [ ] SIFT1M: recall@10 ≥ 0.95 at ef=100 — laptop

## Blockers / open questions
- No cluster access for A or B yet. Use the substitutes in docs/PLAN.md § Local-first.

## Log (newest first, max 8)
- 2026-12-20 day06: FaultInjectionEnv + tests; profiling draft (callgrind)
- 2026-12-20 day05: CRC32C + WalWriter + tests
- 2026-12-20 day04: WAL spec, PosixEnv, RecordingEnv + tests
- 2026-12-20 day03: MetadataStore + filter eval + differential test + benchmarks
- 2026-12-20 day02: DONE — Gate 0 PASS on sift100k; official SIFT1M match 1.0000
- 2026-12-20 day02: data contract + data scripts; Gate 0 synthetic PASS
- 2026-12-20 day01: repo restructured to root; laptop env report added; test_vecs wired into the build
- 2026-12-20 day01: env_report.sh, fetch_sift.sh, io/vecs.h reader + tests; PLAN/ADR updated for no cluster access (A and B)
