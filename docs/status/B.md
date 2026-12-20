# Status — Person B (storage, cluster & data)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 1 (roadmap day; see docs/PLAN.md)
**Gate status:** Gate 0 not run

## Now
Day 1 · B (no-cluster version) — code done and wired into the build (test_vecs in vecdb_tests).

## Next
- Human (B): `./scripts/fetch_sift.sh`, then `./scripts/check.sh` and `build/debug/vecdb_tests --gtest_filter=Vecs.LoadsSift1M`; compare the printed first vector with the NumPy one-liner in test_vecs.cc.
- Day 2 · B — ground truth (CPU), k-means, synthetic metadata (docs/roadmap/day-02.md).

## Day checklist
- [x] scripts/env_report.sh (laptop or cluster; tolerant of missing tools)
- [x] scripts/fetch_sift.sh (download + size check + data/ link)
- [x] src/io/vecs.h fvecs/ivecs reader + tests/unit/test_vecs.cc (6 tests; GCC+ASan/UBSan and Clang pass; SIFT1M test skips without data)
- [ ] Run on real SIFT1M on the laptop (Done-when: 1M×128 base, 10k×128 queries, first vector == NumPy)
- [x] Laptop env report → docs/env/B-laptop.md (i9-13900H, 10 cores/20 threads, AVX2+FMA, no AVX-512, 7.6 GB RAM in WSL, no perf)
- [~] Cluster parts parked (no access) — see docs/PLAN.md

## Blockers / open questions
- No cluster access for A or B yet. Use the substitutes in docs/PLAN.md § Local-first.

## Log (newest first, max 8)
- 2026-12-20 day01: repo restructured to root; laptop env report added; test_vecs wired into the build
- 2026-12-20 day01: env_report.sh, fetch_sift.sh, io/vecs.h reader + tests; PLAN/ADR updated for no cluster access (A and B)
- 2026-12-20 day00: agent kit added (AGENTS.md, status files, roadmap split, check/pack scripts)
