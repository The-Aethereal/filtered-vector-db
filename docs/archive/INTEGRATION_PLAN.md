# Integration plan for the parallel branches (wt-t01 .. wt-t38)

Snapshot taken from `main` with read-only git commands (`git log main..B`, `git diff --stat main...B`). Nothing was merged.
Branches that were still being written at snapshot time are marked PENDING; their uncommitted worktree changes are listed where visible (`git status` in the worktree). Re-run the commands in the last section before merging: the table WILL be stale.

## 1. Branch table (committed work)

| Branch | Commit | Task (inferred from commit) | Files touched | +/- lines |
|---|---|---|---|---|
| t01 | 49cc1ac | kill -9 crash harness | CMakeLists.txt, scripts/crash_loop.sh, tools/crash_harness.cc | +390 |
| t02 | 448c668 | power-loss loop (FaultInjectionEnv) | CMakeLists.txt, tests/unit/test_powerloss.cc, tools/powerloss_lib.h, tools/powerloss_loop.cc | +321 |
| t03 | 745a07e | prefetch in search_layer | src/index/hnsw.cc, src/index/hnsw.h, tests/unit/test_hnsw.cc, docs/profiling/day11_prefetch.md | +85 -2 |
| t04 | 25ad0a4 | tombstones + deletes | CMakeLists.txt, include/vecdb/db.h, src/db/db.cc, src/meta/metadata_store.{h,cc}, tests/unit/test_deletes.cc | +256 -7 |
| t05 | 5d7a388 | vecdb CLI + filter parser | CMakeLists.txt, src/meta/filter_parse.{h,cc}, tests/unit/test_filter_parse.cc, tools/vecdb_cli.cc | +872 |
| t06 | 883f33a | reader/writer locking + concurrency tests | CMakeLists.txt, src/db/db.cc, tests/unit/test_concurrency.cc | +208 -21 |
| t07 | cb84ee5 | planner v1 + Strategy::Auto | CMakeLists.txt, include/vecdb/db.h, src/db/db.cc, src/query/planner.{h,cc}, src/query/strategies.{h,cc}, tests/unit/test_planner.cc, tools/bench_filtered.cc | +206 -14 |
| t08 | cd3539e | Compact() | CMakeLists.txt, src/db/db.cc, tests/unit/test_compaction.cc | +249 -2 |
| t09 | fc04627 | zero-DC local probe | CMakeLists.txt, src/query/local_probe.{h,cc}, tests/unit/test_local_probe.cc | +228 |
| t10 | 42e8118 | bench_threads + bench_sync | CMakeLists.txt, scripts/bench_scaling.sh, tools/bench_sync.cc, tools/bench_threads.cc | +517 |
| t11 | 357847e | final benchmark + aggregation scripts | scripts/aggregate_results.py, scripts/final_bench.sh | +275 |
| t12 | d8c33b3 | reproducibility script + REPRODUCE.md | docs/REPRODUCE.md, results/reference/repro_reference.json, scripts/check_repro.py, scripts/reproduce.sh | +229 |
| t13 | 886552b | arXiv embedding pipeline | docs/arxiv_dataset.md, scripts/arxiv/{embed,gt,select_subset,test_arxiv_pipeline}.py | +380 |
| t14 | 58d32c0 | README draft | README.md | +125 |
| t15 | 654ec56 | DESIGN.md draft | docs/DESIGN.md | +209 |
| t16 | 9ca8355 | paper-search demo | CMakeLists.txt, docs/demo.md, scripts/arxiv/ask.py, tools/paper_search.cc | +498 |
| t23 | ace5d2a | CI matrix | .github/workflows/ci.yml | +84 -2 |
| t24 | 76881de | bm_hnsw + bm_wal | CMakeLists.txt (1 line changed), bench/micro/bm_hnsw.cc, bench/micro/bm_wal.cc | +255 -1 |
| t29 | c1ea648 | changelog, release checklist, retro template | CHANGELOG.md, docs/RELEASE_CHECKLIST.md, docs/RETRO_TEMPLATE.md | +154 |
| t31 | 7698a7c | METHODOLOGY.md | docs/METHODOLOGY.md | +133 |

## 2. PENDING branches (no commits at snapshot)

| Branch | Uncommitted files seen in worktree | Probable scope |
|---|---|---|
| t17, t18, t19, t20, t21, t25, t30, t32, t34, t35, t36, t37 | none yet | unknown; re-check |
| t22 | src/index/hnsw.cc, src/meta/metadata_store.cc | index/metadata perf or correctness tweak (touches the same files as t03 and t04) |
| t26 | scripts/dev_sweep_sift1m.sh, scripts/param_sweep.sh | param sweep scripts |
| t27 | CMakeLists.txt, src/db/db.cc, src/distance/distance.h, src/distance/scalar.cc, tools/bench_filtered.cc, tools/graph_diag.cc, new docs/adr/0012-metrics-and-cosine-storage.md (renumbered from 0005), tests/unit/test_metrics.cc | metrics (cosine/IP) + cosine storage |
| t28 | scripts/{ground_truth,hnswlib_ref,kmeans,vecs}.py, tools/{bench_filtered,gate1,graph_diag}.cc, new scripts/fetch_gist.sh | new dataset support (gist) |
| t33 | src/distance/distance.h, src/distance/scalar.cc, tools/bench_filtered.cc, tools/graph_diag.cc | distance change (looks like a second metrics/SIMD variant overlapping t27) |
| t38 | this doc | integration plan |

## 3. Overlap matrix (files touched by more than one branch)

Committed branches only unless marked (P) = pending/uncommitted.

| File | Branches | Nature of overlap |
|---|---|---|
| CMakeLists.txt | t01, t02, t04, t05, t06, t07, t08, t09, t10, t16, t24, (P) t27 | Every branch appends lines to the same test/tool lists: textual conflicts only, trivial. t24 CHANGES an existing line (+1 -1), most likely to need care. |
| src/db/db.cc | t04, t06, t07, t08, (P) t27 | REAL semantic conflicts (see section 5). |
| include/vecdb/db.h | t04, t07 (+ possibly t27 for metric option) | t04 adds `DbStats` + `stats()` and rewrites the `Checkpoint`/`Compact` comment alignment; t07 edits a comment on the same area. Textual conflict only. |
| src/query/strategies.{h,cc} | t07 only committed | t04 and t07 both rely on `search_filtered` but only t07 edits it. |
| src/index/hnsw.h / hnsw.cc | t03; (P) t22 | t03 adds prefetch members/helpers; t22 touches hnsw.cc. Re-check once t22 commits. |
| src/meta/metadata_store.{h,cc} | t04; (P) t22 | t04 adds `erase`; t22 modifies metadata_store.cc. |
| src/distance/* | (P) t27, t33 only | Two pending branches editing distance.h + scalar.cc: expect a semantic duplicate (see section 5). |
| tools/bench_filtered.cc | t07; (P) t27, t28, t33 | t07 adds `auto` strategy parsing; pending branches edit option parsing/metric. |
| tools/graph_diag.cc | (P) t27, t28, t33 | same three pending branches. |
| tools/gate1.cc | (P) t28 | single branch. |
| tests/unit/test_hnsw.cc | t03 | single branch. |
| scripts/arxiv/* | t13, t16 | disjoint filenames (t13: embed/gt/select_subset/test; t16: ask.py); no conflict. |
| docs | t12, t13, t15, t16, t29, t31 | all new files, disjoint. README.md only t14, CHANGELOG.md only t29. |

Everything else (tools/crash_harness.cc, powerloss_*, vecdb_cli.cc, filter_parse.*, local_probe.*, planner.*, bench_*, bm_*, scripts, docs, CI) is touched by exactly one branch: no conflict.

## 4. Recommended merge order

Rule: foundational engine semantics first, each merge followed by a build + the full unit test run (`ctest`) before the next; tools, tests, scripts and docs last because they are disjoint and cheap.

1. t03 (hnsw prefetch): self-contained in hnsw.h/.cc; do first so later branches rebase on the final hnsw. (If t22 lands, merge it right after, as it also edits hnsw.cc.)
2. t04 (deletes, `MetadataStore::erase`, DbStats, Search strategy wiring): foundation for compaction and the planner. Resolve CMakeLists by appending.
3. t07 (planner + Strategy::Auto) on top of t04: reconcile the Search body (section 5.1).
4. t06 (reader/writer locking): rewrites every public method's locking in db.cc, so merge after t04/t07 changed the Search/Remove bodies and BEFORE t08 so Compact is written against the final lock scheme (section 5.2).
5. t08 (Compact): re-lock it under the t06 scheme, and make sure it handles tombstones from t04 (section 5.3).
6. (P) t22 (hnsw.cc / metadata_store.cc changes) once committed, re-verify against t03/t04.
7. (P) t27 and t33 (distance/metrics): decide which one is canonical, merge one, port the other (section 5.5). Then (P) t28 (dataset tools) which also touches bench_filtered/graph_diag/gate1.
8. t09 (local probe, new files only; hook-up to Search, if any, comes later), t05 (CLI + filter parser, new files).
9. Reliability tests/tools: t01, t02 (harnesses; both append to CMakeLists).
10. Benchmarks: t10, t24, t11, (P) t26.
11. Demo/pipeline: t13, t16.
12. CI: t23 (after code builds under the matrix: it will now exercise gcc/clang/asan/tsan; run t06's concurrency test under tsan as the check).
13. Docs: t12, t15, t14, t31, t29, then regenerate/adjust README/DESIGN/CHANGELOG to match what actually merged. (P) remaining pending branches wherever their content fits.

Merge mechanics: use `git merge --no-ff` per branch on an integration branch (not on main), run `clang-format --dry-run` on conflicted files, build `debug` then `release`, `ctest`, and re-run Gate 1 (`gate1 --dataset sift100k`) after t03/t04/t06/t08 because they change engine behaviour.

## 5. Semantic reconciliation per conflicting pair

### 5.1 t04 vs t07: `VecDB::Search` strategy wiring (db.cc, db.h)
Both replace the unused `Strategy` parameter and both include `query/strategies.h`.
- t04: computes `allowed = meta->eval(filter, live)` once up front (also for `True`, where eval returns live), returns early on `live.isEmpty() || k == 0`, calls `search_filtered(strategy, ...)` for explicit strategies, keeps the old permissive path for `Auto`.
- t07: routes everything through `search_filtered`, with `Auto` meaning planner (`Planner::Plan`), and `True` filter passes `d.live` directly.
Resolution: take t07's behaviour (Auto = planner via `search_filtered`) and t04's structure: compute `allowed` once (it is already restricted to live), keep the early return for an empty live set / k == 0, and drop t04's separate Auto branch so `Auto` always goes to the planner. Both include lines collapse to one. For the `True` filter, `eval` on `True` should return `live`; keep t07's fast path (`d.live`) to avoid an eval copy. Note `search_filtered(Auto)` recurses with the planner's choice; after the merge confirm test_deletes still passes (a deleted node never appears with any strategy) and test_planner still passes. Also confirm `stats` pointer semantics are unchanged.
- db.h: t04 adds `DbStats`/`stats()` and edits the Checkpoint/Compact comment lines; t07 edits the "v0 (Day 7)" comment further down. Keep both (adjacent, non-semantic).
- Header comment at the top of db.cc: t04 leaves it, t07 and t08 and t06 each edit it; rewrite one combined comment by hand.

### 5.2 t06 (locking) vs t04 / t07 / t08 in db.cc
t06 replaces the single `mu` with `writer_mutex` (Insert/Remove/Checkpoint) + `state_mutex` (shared for Search, exclusive for apply), and `poison` becomes an atomic flag + `poison_mu` (`SetPoison`/`GetPoison`). Consequences:
- t04: its `mutable std::mutex mu` change and its `DbStats stats() const` (which does `std::lock_guard<std::mutex> lock(d.mu)`) must become `std::shared_lock<std::shared_mutex>(state_mutex)`; `mu` no longer exists after t06. `ApplyRemove`'s `meta->erase` runs under the exclusive lock already taken by Remove.
- t07: Search body is rewritten by t06 only at the lock line and poison check; reapply t07/t04's body on top of `std::shared_lock<std::shared_mutex> lock(d.state_mutex); GetPoison()`. `search_filtered` and `Planner::MeanDegreeSampled` read the index concurrently: fine, they are read-only, but verify the planner does not cache mutable state (run test_planner + test_concurrency under tsan).
- All `d.poison = ...` writes added by other branches (t08) must be `d.SetPoison(...)`, reads `d.GetPoison()`.

### 5.3 t08 (Compact) vs t06 and t04
- Locking: t08 takes `std::lock_guard<std::mutex> lock(d.mu)` for the whole rebuild. Under t06 it must take `writer_mutex` first, then `unique_lock<shared_mutex>(state_mutex)` for the entire operation (same order and pattern as Checkpoint, which holds both for the whole call). This blocks readers for the rebuild; acceptable for v1, note it in docs. Do NOT build the new index outside the lock without re-validating `last_lsn`.
- Poison: replace `d.poison = ...` with `SetPoison/GetPoison`.
- Deletes (t04): Compact iterates `d.live` and copies attrs via `meta->get(old, a)` (positional columns), then `nmeta->put`. t04 made `erase` drop a node from the inverted bitmaps but leave the column value in place, which is what Compact reads: consistent. After t04, verify the compacted metadata store has no entries for removed nodes (it is rebuilt from live only, so correct) and `DbStats` after Compact reports tombstones == 0 (nodes == live).
- Known caveat from t08's own comment: an attribute never set on a node becomes an explicit 0 after compaction; check this against how t04's/ t07's selectivity estimate (`|S|/n`) treats value 0, and call it out in the CHANGELOG.
- Compact calls `WriteSnapshot`, which t04/t06 do not change, but t06's Checkpoint holds exclusive locks while snapshotting: Compact must do the same.

### 5.4 t03 vs (P) t22 (hnsw.h/.cc)
t03 adds prefetch fields/helpers to `HnswIndex` and edits `search_layer`; t22 edits hnsw.cc. If hunks overlap, keep both; re-run `test_hnsw` and Gate 1 (recall must be identical: prefetch must not change results).

### 5.5 (P) t27 vs (P) t33 (src/distance/*, bench_filtered, graph_diag)
Both edit distance.h and scalar.cc, plus the option parsing in bench_filtered.cc and graph_diag.cc. They appear to implement overlapping features (metrics / cosine versus another distance variant). Do not merge both blindly: pick one as canonical (t27 carries an ADR and tests), then port t33's unique parts. The `Distance` function table and the `--metric` style flag in both tools must exist once. Also t27 touches db.cc (a 10-line removal), so merge it after t06/t08 and resolve there.

### 5.6 (P) t28 vs t27/t33 (tools)
bench_filtered/gate1/graph_diag option parsing is edited by up to three pending branches; each adds flags. Merge sequentially and keep one `--dataset` table.

### 5.7 CMakeLists.txt (12+ branches)
Pure append conflicts. Resolve by keeping all lines, alphabetise within each list, then do one configure. t24 modifies an existing line: confirm what it changed (likely the benchmark target list) and keep it. After the last merge: `cmake -S . -B build/debug && cmake --build build/debug -j2`.

## 6. Cross-cutting checks after the merge
- Gate 1 (`./build/release/gate1 --dataset sift100k --queries 1000 --sync none`) still PASS: replay identical.
- `bench_filtered --strategy auto` works; indep t=1 results unchanged for explicit strategies.
- tsan: test_concurrency, test_compaction, test_deletes.
- A crash harness run (t01/t02) AFTER Compact (t08) is merged, to exercise the Compact commit point.
- Snapshot format: none of the branches above changes on-disk formats; (P) t27 may (cosine storage). Check its ADR before merging and bump format version if so.

## 7. Commands to refresh this plan
```
cd /home/claude/filtered-vector-db
git branch --list 'wt-t*'
for b in $(git branch --list 'wt-t*' | tr -d '*+ '); do echo "== $b"; git log --oneline main..$b; git diff --stat main...$b; done
git -C /home/claude/wt-tNN status --porcelain   # uncommitted work in a pending branch
```
