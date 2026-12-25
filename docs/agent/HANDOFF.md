# Handoff — state at 2026-12-26 (for a fresh agent session)

Read this, then `AGENTS.md` (reading protocol) and `docs/status/B.md`. Don't re-read anything else unless the task needs it.

## Who does what
- The agent is the sole engineer and acts as **both A and B**. Commits: `dayNN-<A|B>: ...`; push straight to `main`; the agent also pushes the `v1.0` tag.
- Make routine decisions yourself (dependencies, small interface changes, file layout); ask only for what a human alone can provide (logins, keys, approvals).
- Before every push: `./scripts/check.sh debug` + `asan` + a Clang build; then confirm GitHub CI is green. Never weaken or skip tests.
- The IITB machine (Prajna) may be used over ssh for heavy runs: rules in `docs/cluster.md`. No fixed sleeps; poll.

## State
- Gates 0–3 PASS (Gate 3 so far on the reference laptop only); 225 tests green on gcc/clang × debug/asan/release + tsan subset.
- Benchmarks: `results/final/2026-12-20/` (SIFT), `results/arxiv/2026-12-26_d100k.md` (paper search). README is written from them.
- Demo: `docs/demo.gif` / `.mp4`, recorded from real output by `scripts/record_demo.py`.
- Version string 1.0.0; WAL header v2 (ADR 0013).

## Left to do
1. Gate 3 on Prajna from a fresh clone (`fetch_sift.sh`, `make_derived.sh sift100k`, `reproduce.sh`): recall within ±0.005 of the reference. Needs the login details from the human. Record it in `docs/GATES.md`, `docs/cluster.md` and the README.
2. `docs/RELEASE_CHECKLIST.md`, tag `v1.0`, GitHub release.
3. Human: VectorForge submission form by **2027-01-20**; a narrated video only if wanted (`docs/DEMO_VIDEO.md`).

## Pitfalls
- A global git `insteadOf` rule that rewrites https GitHub URLs to ssh makes FetchContent hang if ssh to GitHub is not set up. Use a separate `GIT_CONFIG_GLOBAL`.
- CRoaring writes into its source directory at configure time: don't share one `FETCHCONTENT_SOURCE_DIR_ROARING` between builds configured at the same moment.
- The power-loss tests wait on fsync, not CPU: a full `check.sh` takes several minutes on a busy disk. `CTEST_PARALLEL_LEVEL=5` helps.
