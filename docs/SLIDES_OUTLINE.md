# Slide outline (Day 19)

Optional: the video needs no slides (`docs/DEMO_VIDEO.md`). For a talk: eleven slides, one message per slide; numbers come from `results/*.json`.

1. **Title.** Filtered Vector DB: HNSW, metadata filters, crash-safe writes. Names of A and B. Team entry for ACM VectorForge.
2. **Problem.** Vector search plus "only 2020 onward, category cs.LG". Two naive answers and why each fails: filter after search (empty results), filter before (full scan). One example query.
3. **Architecture: module layers.** Seven modules (core, distance, index, meta, storage, query, db). Only `db/` sees everything. The index does no file I/O. Source: `docs/ARCHITECTURE.md`.
4. **Write path and search path.** Write: WAL append, fsync, then apply to index and metadata, then ack. Search: planner picks one of four strategies (pre, post, strict, permissive).
5. **Durability model.** WAL record, fsync, ack. Checkpoint writes a snapshot via temp file, fsync, rename, directory fsync. Recovery loads newest valid snapshot, replays newer WAL.
6. **Recall vs hnswlib.** Table or plot: recall@10 at each `ef` on SIFT100k for our index and hnswlib with the same M and efC. Caption carries the numbers, not adjectives.
7. **Filter selectivity and the percolation knee.** Recall and QPS against selectivity for the four strategies on the independent regime. Mark budget-hit points. Annotate the knee near 1/d-bar. Note that the components plot is [PLANNED].
8. **Correlated and anti-correlated filters.** Same sweep for the corr and anti regimes; show where strict traversal breaks earlier or later.
9. **Crash test and power-loss test.** kill -9 results: acked records, lost records (target 0), extra records (at most one). Power-loss test: fsync removed, test fails. Note that kill -9 alone does not test fsync.
10. **Results chart.** Recall@10 vs QPS, our index against hnswlib, plus snapshot load time for SIFT1M and peak RSS. Single headline chart with a three-sentence reading.
11. **What we learned and what we would change.** Three bullets: the graph disconnects under strict filters; durability needs both kill and power-loss tests; a fallback to pre-filter keeps tail latency bounded. Then one thing we would cut.
12. **Thank you and links.** Repo link, README link, demo video link, contact for each presenter. Optional: paper-search screenshot as a backup slide for questions.
