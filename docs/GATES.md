# Gates 0–3

A gate is a checkpoint where we compare the project with the plan and, if we are behind, take
cuts from the ordered cut list (`docs/roadmap/risks-and-cuts.md`, `docs/PLAN.md`). Every cut gets
one sentence of why in `docs/adr/`.

| Gate | Day | Status |
|---|---|---|
| 0 | 2 | PASS 2026-12-20 (sift100k; official SIFT1M GT match 1.0000) |
| 1 | 7 | PASS 2026-12-20 (sift100k) |
| 2 | 12 | PASS 2026-12-20 (sift100k; permissive s=1% 1.000 after budget→Pre fallback) |
| 3 | 17 | PASS 2026-12-21; second machine PASS 2026-12-26 (Prajna, AMD EPYC, GCC 15.1): recall Δ 0.0000 on 6 points |

## Gate 0 — measuring stick is right (Day 2)
- Criterion: C++ brute force on 100 filtered queries equals the Python (GPU-free) ground truth.
- Command: `./build/release/bench_filtered --dataset sift100k --gate0`
- Result: PASS.
- If it fails: fix before any HNSW work (re-verify GT; see risk 5).

## Gate 1 — durability v0 (Day 7)
- Criterion: insert 100k through the WAL, exit without checkpoint, reopen: identical ids in identical
  order on 1,000 queries.
- Command: `./build/release/gate1 --dataset sift100k --queries 1000 --sync none`
- Result: PASS. 100k inserts 31.5 s, replay 34.6 s, WAL 53.7 MiB, 1000 queries identical.
- Cuts triggered: more than one day behind means cuts 1–3 (NEON, pybind11, ACORN two-hop). Not
  triggered by this result; record the decision in `docs/adr/`.

## Gate 2 — health check (Day 12)
Criteria (docs/roadmap/day-12.md):
1. CI green, including the ASan job with 20 crash-harness iterations (manual: check CI).
2. `vecdb_cli build` + `search` reach recall@10 >= 0.97 vs brute force on SIFT10k, and the
   kill-and-reopen test passes (CLI test suite).
3. `docs/adr/0002-scope.md` records status vs plan and any cuts.
4. Engine end to end (automated by `tools/gate2.cc`): filtered recall per strategy and
   selectivity; reopen after a mid-build checkpoint; deletes survive reopen; reopen from
   snapshot alone.
- Command: `./build/release/gate2 --dataset sift100k --queries 200 --sync none`
  (needs `data/derived/sift100k/{attrs.ivecs,gt/indep_s*}`; use `--dataset sift10k` for a quick run).
  Exit 0 = pass, 1 = fail, 2 = usage/IO error. Prints `[PASS]`, `[FAIL]`, `[INFO]` or `[SKIP]` per line.
- Thresholds (mean recall@10): auto >= 0.95 at all selectivities; pre >= 0.99; post and strict
  >= 0.90 at 50% and >= 0.95 at 100% (informational below); permissive >= 0.90 at 0.1–10%,
  >= 0.95 at 50–100%. Edit the table in `gate2.cc` if the measured curve justifies it.
- Note: `Strategy` was still ignored by `VecDB::Search` on the base this tool was written
  against (all runs behave as permissive). Strategy rows become meaningful once the planner
  branch is merged.
- If still behind: take cuts 4–7 (thread/sync mini-benchmarks, planner v2, compaction,
  anti-correlated regime) and record each in `docs/adr/0002-scope.md`.

## Gate 3 — reproducibility (Day 17): PASS 2026-12-21, second machine PASS 2026-12-26
One command (`scripts/reproduce.sh`) rebuilds from the commit, runs Gate 0 + Gate 1 + a reduced
benchmark, and compares with `results/reference/repro_reference.json` (recall within ±0.005; QPS
reported, not gated).
- Blessed 2026-12-21 (commit b0c20e4, sift100k, 200 queries); verified the same evening:
  Gate 0 PASS, Gate 1 PASS (100k inserts with fsync per record 462 s, replay 16.2 s, 1000 queries
  identical), all 6 reference points recall Δ = 0.0000, QPS −16 % … +11 % → **REPRODUCED**.
- Fresh clone, same laptop, 2026-12-26 (commit a2bdeb9, WAL header v2): SIFT downloaded again (78 s),
  derived data rebuilt (66 s), `reproduce.sh` 1,120 s. Gate 0 PASS, Gate 1 PASS, recall Δ = 0.0000 on
  all 6 points → **REPRODUCED**. QPS was 1–37 % below the reference; an alternating run of the commits
  before and after the change (95af02e, a2bdeb9; one core, 9 repetitions) differs by at most 2.2 %
  best-of-9, so the gap is machine state, not code.
- **Second machine, 2026-12-26** (Prajna, IIT Bombay; commit a2bdeb9, fresh clone, `a40` node, 16 of its
  cores, no GPU; `scripts/slurm/gate3_prajna.sbatch`): 2× AMD EPYC 7313, GCC 15.1.0, Rocky Linux 8.10,
  against the reference i9-13900H, GCC 13.3, WSL2. `fetch_sift.sh` read the original archive from a local
  copy (ftp is blocked there; sizes verified); k-means, attributes and ground truth were recomputed (52 s).
  Gate 0 PASS; Gate 1 PASS (100k inserts with fsync per record 27.7 s, replay 13.8 s, 1000 queries
  identical); `reproduce.sh` 166 s → **REPRODUCED**. All 225 tests pass there too.

| point (sift100k, ef=100) | reference recall | Prajna recall | Δ | reference QPS | Prajna QPS |
|---|---|---|---|---|---|
| permissive, correlated, 10 % | 0.9945 | 0.9945 | 0.0000 | 8,441 | 9,642 |
| permissive, independent, 10 % | 1.0000 | 1.0000 | 0.0000 | 1,607 | 1,688 |
| post, independent, 50 % | 0.9940 | 0.9940 | 0.0000 | 8,176 | 10,223 |
| pre, anti-correlated, 1 % | 1.0000 | 1.0000 | 0.0000 | 29,721 | 33,002 |
| strict, independent, 10 % | 0.5790 | 0.5790 | 0.0000 | 7,680 | 9,113 |
| strict, independent, 1 % | 1.0000 | 1.0000 | 0.0000 | 35,286 | 35,299 |

## Never cut
Hand-written HNSW checked against brute force; WAL + recovery + kill -9 harness; four strategies
plus planner v1; SIMD; the final chart; the VectorForge requirements (cosine kernel, CLI bulk build,
paper search, 1k/10k/100k/1M table, DESIGN.md).
