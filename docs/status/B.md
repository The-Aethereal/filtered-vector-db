# Status — Person B (storage, cluster & data)

> Agents: rewrite Now/Next/Blockers at the end of every session; newest Log line on top; keep ≤ 8 log lines and this file ≤ ~60 lines.

**Current day:** 3 (roadmap day; see docs/PLAN.md)
**Gate status:** Gate 0 PASS (2026-12-20, sift100k)

## Now
Day 2 · B — scripts done and tested on synthetic data; waiting for the real-data runs on the laptop.

## Next
- Human (laptop, ~10–20 min total), from the repo root:
  1. `uv venv && source .venv/bin/activate && uv pip install numpy torch`
  2. `python3 scripts/kmeans.py --dataset sift100k && python3 scripts/gen_attrs.py --dataset sift100k && python3 scripts/ground_truth.py --dataset sift100k --queries 1000`
  3. `./scripts/check.sh release && build/release/bench_filtered --dataset sift100k --gate0` → expect "Gate 0: PASS"
  4. `build/release/bench_filtered --dataset sift1m --regime official --queries 1000` → expect ≥ 0.999
  5. Same as step 2 with `--dataset sift1m` (bigger; run when the laptop is free). Paste the outputs to Claude.
- Then Day 3 · B — MetadataStore, Roaring bitmaps, filter AST.

## Day checklist
- [x] Day 1 B done; real SIFT1M first vector = 0 16 35 5 32 31 14 10 ✓
- [x] docs/data.md — file contract (formats, attrs, regimes, ties)
- [x] scripts/vecs.py, kmeans.py, gen_attrs.py, ground_truth.py (+ --check-official), README_data.md (written by Sonnet, reviewed)
- [x] scripts/test_data_scripts.py: GT == naive float64 sort for all 15 filters; card/nclusters checks — passes
- [x] GT for 3 regimes × 5 selectivities on sift100k (laptop)
- [ ] Same for sift1m (laptop, when free; first needed Day 13)
- [~] GIST100k — deferred (data not downloaded; needed only for the Day 11 SIMD story)

## Blockers / open questions
- No cluster access for A or B yet. Use the substitutes in docs/PLAN.md § Local-first.

## Log (newest first, max 8)
- 2026-12-20 day02: DONE — Gate 0 PASS on sift100k; official SIFT1M match 1.0000
- 2026-12-20 day02: data contract + data scripts; Gate 0 synthetic PASS
- 2026-12-20 day01: repo restructured to root; laptop env report added; test_vecs wired into the build
- 2026-12-20 day01: env_report.sh, fetch_sift.sh, io/vecs.h reader + tests; PLAN/ADR updated for no cluster access (A and B)
- 2026-12-20 day00: agent kit added (AGENTS.md, status files, roadmap split, check/pack scripts)
