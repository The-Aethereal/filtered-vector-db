# Status — Person A (index & query)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 1 (roadmap day; see docs/PLAN.md)
**Gate status:** Gate 0 not run

## Now
Day 1 · A — done by Claude acting for B (2026-12-20). **A: please review the Day 1 PR** (CMake, presets, CI, ADR 0004, CONTRIBUTING draft).

## Next
- Day 2 · A — brute force, recall@k, bench_filtered skeleton (docs/roadmap/day-02.md).
- Confirm/edit CONTRIBUTING.md (house rules) with B.

## Day checklist
- [x] Folder layout, .gitignore, .clang-format
- [x] CMakeLists.txt: vecdb_core + vecdb_tests; -Wall -Wextra -Wpedantic -Werror on our targets (cmake/Warnings.cmake)
- [x] CMakePresets.json: debug, release, asan (ASan+UBSan), tsan — configure/build/test presets
- [x] GoogleTest v1.17.0 + Google Benchmark v1.9.4 via FetchContent (SYSTEM)
- [x] CRoaring v5.7.1 via FetchContent instead of vendoring (ADR 0004)
- [x] Smoke tests (version, Roaring AND/OR) + bm_smoke benchmark
- [x] .github/workflows/ci.yml: Ubuntu gcc + clang × release + asan
- [ ] CI green on GitHub (after first push)
- [~] Offline rebuild check on a cluster compute node — parked (no cluster)

## Blockers / open questions
- No cluster access for A or B yet. Use the substitutes in docs/PLAN.md § Local-first.

## Log (newest first, max 8)
- 2026-12-20 day01: skeleton, presets, deps, CI, smoke tests (by Claude for B; 8 tests pass on gcc debug/asan/release + clang)
- 2026-12-20 day00: agent kit added (AGENTS.md, status files, roadmap split, check/pack scripts)
