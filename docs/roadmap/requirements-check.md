# Checklist: everything `final-outputs.md` demands

Status at commit `0b93385` (Day 9 done). Legend: [x] done, [~] partial, [ ] not started. "Day" is the roadmap day that
delivers it (days from `docs/roadmap/day-NN.md`; Day 18 A/B and Day 19 cover the write-ups). Checked by `ls` / grep.

## README (11 sections of the README structure list; no `README.md` exists yet)

- [ ] 1. Title, one-sentence pitch, demo-video link (Day 18 A; video Day 19)
- [ ] 2. Headline chart at the top plus a three-sentence reading (Day 16 data, Day 18 A)
- [ ] 3. Quickstart, 4 commands (clone, `cmake --preset release`, `scripts/fetch_sift.sh`, `bench_filtered --dataset sift100k`) plus one CLI example. `scripts/fetch_sift.sh` and `bench_filtered` exist [~]; `vecdb_cli` does not (Day 12). Someone else must follow it (Day 18 A)
- [ ] 4. FR1–FR10 table (draft: `docs/FR_TABLE.md`)
- [ ] 5. Architecture: module diagram, write path, recovery path (source: `docs/ARCHITECTURE.md` [~])
- [ ] 6. Durability guarantees, with measured claims (500 kill -9, 1,000 fault-injection runs; needs Day 10 B harness; write-up Day 18 B)
- [ ] 7. Benchmark methodology, hardware table, Recall@K note (min(K,|S|) vs K)
- [ ] 8. Results and findings: main chart; per-regime small multiples; component-count and directed-reachability plot; SIMD speedup table; thread-scaling plot; 1k/10k/100k/1M table; SIFT100k M/efC plots; paper-search demo; surprises (all need Day 16 data)
- [ ] 9. Design decisions linking to `docs/adr/` (only ADR 0001 and 0004 exist [~]; needed: why HNSW, exact selectivity from bitmaps, writer mutex + shared_mutex, cuts)
- [ ] 10. Limitations and next steps
- [ ] 11. References (HNSW, ACORN, Filtered-DiskANN, Roaring, LevelDB log format, ANNBenchmarks)

## Requirements and constraints

- [~] FR1–FR10 traceability table (`docs/FR_TABLE.md` written; copy into README on Day 18)
- [x] Engine uses no FAISS/hnswlib/Annoy/Milvus/ChromaDB/Pinecone (hnswlib only in `scripts/hnswlib_ref.py`; verified by grep of `src/` `include/`: only a code comment mentioning hnswlib in hnsw.cc **(re-grep at freeze)**)
- [~] Tests named in the FR table: `test_distance.cc` missing (Day 10 A); CLI tests missing (Day 12)

## DESIGN.md (top level, absent; Day 18 A)

- [ ] Architecture: module table, write/read/recovery paths, lock order
- [ ] Algorithms: HNSW (Alg. 1–5, heuristic), four filter strategies, planner v1/v2, WAL reader rule, snapshot + retention
- [ ] Complexity analysis (brute force, HNSW build/query, memory, per-strategy DCs, WAL append, recovery)
- [ ] Design decisions: ADR links, why no mmap, stateless level hash, measured latency for the planner
- [ ] Limitations
- [ ] Tooling note (implementation constraint; pretrained embedding models allowed)

## Benchmark methodology (all Day 15–16 work; `results/` is empty)

- [ ] One index (M=16, M0=32, efC=200, seed 42) loaded from one snapshot
- [ ] Same 10k queries per point and regime, never inserted
- [ ] Equal-recall comparison: ef sweep {10..512}, post-filter alpha {1,2,4,8}, cap 2,048, Pareto frontier
- [ ] Planner params fit on query half A, evaluated on half B (planner is Day 14/15)
- [ ] Exact filtered ground truth from GPU, verified vs C++ brute force (Gate 0): `scripts/ground_truth.py` and `bench_filtered --gate0` exist [~], no recorded result
- [ ] Whole node, pinned core, numactl, core recorded in JSON
- [ ] Warm-up, 5 repetitions, median with min–max, flag spread > 5%
- [ ] QPS plus p50/p99 per query, filter share reported separately
- [ ] Distance computations per query recorded (`SearchStats`/DC counters exist in `src/index/search_stats.h` [~])
- [ ] Results JSON with commit, dirty flag, compiler flags, lscpu, cores, pinned core, node, FS type, date, dataset hash, seeds, params; `plot.py` reads only JSON (no `plot.py`)
- [ ] Build time and memory reported separately
- [ ] VectorForge scaling suite N = 1k/10k/100k/1M: recall@10, mean/p99 latency, build time, RSS, index bytes, speedup at recall >= 0.90 and 0.95
- [ ] SIFT100k sweep over M {8,16,32}, efC {100,200,400}
- [ ] Reference lines: hnswlib (`scripts/hnswlib_ref.py` exists [~], no run) and GPU batched brute force labelled as batched throughput

## Charts and figures

- [ ] Headline two-panel figure (recall and best QPS at recall >= 0.90 vs selectivity, log x; planner as thick line)
- [ ] Correlated and anti-correlated small multiples (anti-correlated regime: Day 13 A)
- [ ] Component-count (percolation) and directed-reachability plot (`tools/graph_diag.cc` exists [~], Day 9 A)
- [ ] SIMD speedup table (Day 10/11), thread-scaling plot (Day 15 B)
- [ ] 1k/10k/100k/1M unfiltered table; M/efC trade-off plots

## Other deliverables

- [ ] `scripts/embed_arxiv.py`, `scripts/paper_search.py` (FR10, Day 17–18)
- [ ] Demo video up to 10 minutes: architecture, kill -9 durability demo, filtered chart, paper search; public link opens without permission (Day 19)
- [ ] Resume bullets with measured numbers (after Day 16)
- [ ] Interview-question prep, both halves of the project, mock interviews (Day 19)
- [ ] Durability write-up and crash-testing (Day 18 B)
- [ ] Code freeze (Day 19); VectorForge submission, deadline 20 Jan 2027 (Day 20)
- [ ] Optional: pybind11 bindings (Day 18 A), NEON on Mac (Day 18)
