# Release checklist (v1.0)

Released 2026-12-26 from commit 3b966f3: https://github.com/The-Aethereal/filtered-vector-db/releases/tag/v1.0

Deadline: VectorForge submission by **20 Jan 2027**.

## 1. Freeze
- [x] `git status` clean, no open PRs, `main` pushed.
- [x] `./scripts/check.sh debug` and `asan`, and a Clang build with tests, pass on the frozen commit.

## 2. Version
- [x] `version()`, `CMakeLists.txt` and `Smoke.Version` say `1.0.0`.
- [x] `CHANGELOG.md`: `[Unreleased]` moved under `## [1.0.0] - YYYY-MM-DD`.

## 3. Evidence
- [x] Gate 3 from a fresh clone on a second machine, recorded in `docs/GATES.md`.
- [x] Every README number points to a file in `results/` or a gate.
- [x] FR1–FR10 done in `docs/FR_TABLE.md`.
- [x] Demo recorded and linked from the README (`docs/demo.gif`, `docs/demo.mp4`).
- [x] `LICENSE` (MIT) present; repository public.

## 4. Release
- [x] README "Project status" marked complete.
- [x] GitHub CI green on the commit to be tagged.
- [x] `git tag -a v1.0 -m "vecdb 1.0.0"`, `git push origin v1.0`, GitHub release with the key results.

## 5. Human only
- [ ] Submit the repository link to VectorForge before 20 Jan 2027.
- [ ] Optional: narrated video (`docs/DEMO_VIDEO.md`), retrospective (`docs/RETRO_TEMPLATE.md`).
