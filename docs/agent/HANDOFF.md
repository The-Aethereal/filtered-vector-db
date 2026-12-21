# Handoff — state at 2026-12-21 (for a fresh agent session)

Read this, then `AGENTS.md` (reading protocol) and `docs/status/B.md`. Don't re-read anything else unless the task needs it.

## Who does what
- The agent is project lead and acts as **both A and B** (partner A is away). Commits: `dayNN-<A|B>: ...`; push straight to `main`. Tag pushes are refused — the human tags.
- Make routine decisions yourself (licences, dependencies, small interface changes); ask only before destructive actions.
- Use cheaper subagents (Sonnet/Haiku) for well-specified work; review their output. Avoid fixed `sleep`s.
- Before every push: `./scripts/check.sh debug` + `asan` + a Clang build; then confirm GitHub CI is green.
- Real-data runs (SIFT, 7.6 GB RAM WSL laptop) are the human's: give exact command blocks from the repo root, ask for a tarball/last lines back. Keep stdout line-buffered; warn against duplicate `nohup` jobs (`jobs` first) and an exported `OUT`.
- End of each working day: upload one `git archive` zip named `vecdb-YYYY-MM-DD-<tag>.zip` to the Google Drive folder `vecdb-agent-kit`.

## State
- Days 0–18 engineering done; **Gates 0–3 PASS**; ~214 tests green on gcc/clang × debug/asan/release + tsan subset.
- Final results: `results/final/2026-12-20/` (summary.md, plots); README is written from them.
  Headlines: SIFT100k recall 0.9958 @ef=100 (= hnswlib), SIFT1M 0.981; filtered up to 152× brute force; auto planner (v2) within 0.75–0.98 of the best fixed strategy on SIFT1M; kill -9 / power-loss loops 0 violations.
- Gate 3: `scripts/reproduce.sh` vs `results/reference/repro_reference.json` (recall Δ 0.0000 on all 6 points).

## Left to do
1. **Paper-search demo** (the last missing VectorForge item): the human gets arXiv metadata and runs `docs/arxiv_dataset.md` (needs `sentence-transformers`); then test `tools/paper_search` end to end and add it to README + demo script.
2. Cleanups: CLI `stats` lacks vector counts; `paper_search` doesn't print the chosen strategy; metric not recorded in WAL-only DBs; Pareto vs QPS chart colours differ; README demo-video link TODO.
3. Human (Days 19–20): demo video (`docs/DEMO_VIDEO.md`), teach-back with A, mock interviews (`docs/INTERVIEW_PREP.md`), `git tag v1.0` + push, VectorForge submission by **2027-01-20**. Optional: Gate 3 on A's machine from a fresh clone.
