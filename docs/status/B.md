# Status — Person B (storage, cluster & data)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 1 (roadmap day; see docs/PLAN.md)
**Gate status:** Gate 0 not run

## Now
Day 1 · B (no-cluster version) — code done; waiting for A's CMake skeleton to wire the test in.

## Next
- When A's skeleton lands: add `src/io` to the include path and `tests/unit/test_vecs.cc` to the test target; define `VECDB_SOURCE_DIR` (= `${PROJECT_SOURCE_DIR}`) for that test.
- Human (B): WSL setup, `./scripts/fetch_sift.sh`, `./scripts/env_report.sh > docs/env/B-laptop.md`, then run the tests and compare the printed first vector with the NumPy one-liner in test_vecs.cc.

## Day checklist
- [x] scripts/env_report.sh (laptop or cluster; tolerant of missing tools)
- [x] scripts/fetch_sift.sh (download + size check + data/ link)
- [x] src/io/vecs.h fvecs/ivecs reader + tests/unit/test_vecs.cc (6 tests; GCC+ASan/UBSan and Clang pass; SIFT1M test skips without data)
- [ ] Run on real SIFT1M on the laptop (Done-when: 1M×128 base, 10k×128 queries, first vector == NumPy)
- [ ] Laptop env report → docs/cluster.md laptop table
- [~] Cluster parts parked (no access) — see docs/PLAN.md

## Blockers / open questions
- No cluster access for A or B yet. Use the substitutes in docs/PLAN.md § Local-first.

## Log (newest first, max 8)
- 2026-12-20 day01: env_report.sh, fetch_sift.sh, io/vecs.h reader + tests; PLAN/ADR updated for no cluster access (A and B)
- 2026-12-20 day00: agent kit added (AGENTS.md, status files, roadmap split, check/pack scripts)
