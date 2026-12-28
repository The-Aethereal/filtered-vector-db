# Handoff — state at 2026-12-29 (for a fresh agent session)

Read this, then `AGENTS.md` (reading protocol) and `docs/status/B.md`. Don't re-read anything else unless the task needs it.

## Who does what
- The agent is the sole engineer and acts as **both A and B**. Commits: `dayNN-<A|B>: ...`; push straight to `main`; the agent also pushes the `v1.0` tag.
- Make routine decisions yourself (dependencies, small interface changes, file layout); ask only for what a human alone can provide (logins, keys, approvals).
- Before every push: `./scripts/check.sh debug` + `asan` + a Clang build; then confirm GitHub CI is green. Never weaken or skip tests.
- The IITB machine (Prajna) may be used over ssh for heavy runs: rules in `docs/cluster.md`. No fixed sleeps; poll.

## State
- **v1.1 is finished on the branch `v1.1`** (not tagged): settings owned by the engine, checkpoint and compaction beside searches, batch insert,
  planner v3, the paper search site in `web/`, a smaller test suite. Work so far, rules that must not break and known problems: `docs/V1_1_PLAN.md`.
  The human decides about `main` and the contest entry; until then don't push to `main` or tag.
- **v1.0.1 released 2026-12-26** (input validation, attribute-name check, Python fixes, Docker). Gates 0–3 PASS, Gate 3 also on a second machine (Prajna, AMD EPYC, GCC 15.1); 230 tests green on gcc/clang × debug/asan/release + tsan subset.
- Benchmarks: `results/final/2026-12-20/` (SIFT), `results/arxiv/2026-12-26_d100k.md` (paper search). README is written from them.
- Demo: `docs/demo.gif` / `.mp4`, recorded from real output by `scripts/record_demo.py`.
- Version string 1.0.1; WAL header v3 (ADR 0013, 0014).

## Known limits worth improving
Writes wait during `Checkpoint()` and `Compact()`; one writer at a time; single-threaded build; all vectors in memory.

## Left to do
Human only: VectorForge submission form by **2027-01-20**; a narrated video only if wanted (`docs/DEMO_VIDEO.md`).

## Pitfalls
- ThreadSanitizer fails to start on some WSL kernels ("unexpected memory mapping"): run the build and tests under `setarch x86_64 -R`.
- `python_binding` and `cli_smoke` run the files of the checkout: don't edit those while the suite runs.
