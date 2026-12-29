# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project aims to follow [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

This changelog was reconstructed from `git log --oneline` on Day 20. Entries are grouped by
roadmap day. Days 0 to 2 (skeleton, CI, brute force, Gate 0) have no commits on this branch,
so those entries come from the status logs (`docs/status/B.md`) and should be checked against
the full history.

## [Unreleased]

### Fixed

- "Compare all four ways" on the site was unfair: the planner always ran last, with a warm processor, and looked up to 5 times as fast as the same
  work under another name. The ways now take turns.
- The site asks once more when an answer stops halfway or a connection breaks. Before, the visitor waited 20 seconds and got an error.

## [1.1.0] - 2026-12-29

Databases made by 1.0.x open as before and give the same results.

### Fixed

- **A database made by one tool opens in every other.** The engine stores the dimension, metric, attribute names
  and index settings in `vecdb.meta`, so a database opens from its directory alone (`Options::dim = 0`,
  `vecdb_open_existing`, `vecdb.VecDB(path)`, every CLI command). Before, the CLI could not open a Python database
  and Python returned wrong scores for a CLI cosine database (ADR 0015).
- **Index settings can no longer change by accident.** Log replay and `Compact()` rebuilt the graph with whatever
  `M` the caller passed; they now use the stored value.
- Empty and repeated attribute names are refused when a database is created. Old databases that have them still open.
- `vecdb --help` and `--version` work, and usage errors point to them. `--dim`, `--M` and `--efc` values above
  4294967295 are refused instead of wrapping around, and `--attr` can be given in any order.
- **A huge `k` in Python no longer allocates memory for results that cannot exist.** Any call on a closed `VecDB` raises
  `VecDBError` instead of passing a null handle.
- **A NUL character no longer cuts a filter or an attribute name short in Python**, and a filter that is not text is refused
  instead of ignored. Wrong argument types raise `VecDBError` with an explanation.
- **A fresh clone builds without Git access to GitHub.** Dependencies are small downloads with checksums (1.6 MB for CRoaring instead of
  a 300 MB repository). Before, a Git set up for SSH made the first build wait forever (ADR 0019).
- **The CLI refuses flags it does not know.** `--filtr` used to search without a filter.

### Added

- `vecdb backup --dir D --to E` copies the last checkpoint, also while another program has the database open.
- Filters understand `!=`, `<`, `<=`, `>` and `>=`. As with `NOT a = 1`, `a != 1` also matches vectors without the attribute.
- C and Python reach everything the engine does: index and maintenance settings (`vecdb_options`, `vecdb_open_with`; keyword
  arguments of `VecDB`), `vecdb_insert_batch` / `insert_many`, `vecdb_compact` / `compact`.
- **Automatic checkpoints**, on by default: after 10,000 writes and a quarter of the vector count, so the log and the next
  open stay short. `Options::checkpoint_every = 0` turns them off. Automatic compaction (`compact_at`) is off by default.
- The site finds exact titles, names and arXiv numbers, not only similar meaning.
- **A website for the paper search** (`web/`, `./run_site.sh`, `web/Dockerfile`): search 9,762 bundled papers by meaning, compare
  the four strategies on the same question, reading list and daily set in the browser. Read-only.
- `scripts/bug_hunt.py` and `docs/BUG_HUNT.md`; `scripts/mutation_check.py` and `scripts/coverage.py`.
- `ef` (search effort) per search, search statistics with the strategy that ran, live and deleted counts, and reading a
  stored vector back: in C++ (`VecDB::Search`, `GetVector`), C (`vecdb_search_ex`, `vecdb_get_stats`,
  `vecdb_get_vector`) and Python (`search_with_stats`, `stats`, `get_vector`). The CLI has `search --ef`.

### Faster

- **One paper question: 8.8 s -> 5 ms** through the website, which loads the model and the database once. `ask.py` without a
  question does the same in a terminal.
- **Better answers from `auto` on clustered data** at about the same speed: lowest recall of any filter 0.60 -> 0.88, never
  clearly worse than the exact scan (ADR 0018). Unchanged on SIFT and arXiv.
- **Searches run during `Checkpoint()` and `Compact()`.** Compacting 40,000 x 64-d vectors stalled a search for 12.6 s; the
  slowest search is now under 0.1 s. Writes still wait (ADR 0016).
- `InsertBatch` shares one fsync between many inserts (ADR 0017).
- Deletes no longer slow down with the number of distinct attribute values: 0.43 ms -> 0.002 ms with 40,000 values.
- Range filters over many distinct values read the column once instead of merging a bitmap per value: the filter part of a
  search is 3x faster at 40,000 rows and 6x at 200,000.

### Changed

- New cosine databases made by the CLI use the engine's cosine metric, so `vecdb search` prints `1 - cos` for them.
  CLI cosine databases from 1.0.x keep their results and their `-cos` distances, in every tool.
- The test suite takes 27 s instead of 657 s with the same line coverage (`docs/TEST_PURGE.md`).
- `paper_search` no longer writes `paper_search.cfg`; the engine stores the same settings.

## [1.0.1] - 2026-12-26

Bug fixes found by a review after 1.0.0. With default settings and finite vectors, 1.0.0 was not
affected by the first two. The search code did not change, so the published benchmarks still apply. The durability
checks were repeated on this version: 170 `kill -9` runs (7,219 acknowledged operations), 1,000 simulated
power losses x 2 sync policies and Gate 1 on SIFT100k, with 0 violations.

### Fixed

- **Data loss with out-of-range index settings.** `M` outside 2..1024 or `M0` outside `M`..4096 was accepted,
  but no snapshot with it could be loaded, so the database could not be opened again once checkpoints
  had removed the older log (`M = 1` crashed). `VecDB::Open` and the CLI now refuse such settings.
- **NaN and infinite vectors** were accepted and broke searches for other vectors. Insert and search now
  return `InvalidArgument`, also for components so large that the squared length overflows a float. A database that already contains one still opens; delete that id.
- **Attribute names are checked on reopen.** Swapped or renamed attributes silently filtered the wrong column.
- **`Compact()` no longer changes filter results.** Attributes that were never set became an explicit 0.
- **Python / C API:** the full filter language works (`BETWEEN`, `IN`, `AND`, `OR`, `NOT`), attributes can be
  given in any order, and out-of-range ids or values raise an error instead of wrapping around.

### Added

- `Dockerfile` with a one-minute demo; CI builds and runs it.
- The Python binding tests run in CI.
- README: prerequisites and a virtual environment in the quickstart.

### Changed

- WAL header version 3 records a checksum of the attribute names (ADR 0014). Older logs still open; 1.0.0
  refuses version 3.
- `docs/METHODOLOGY.md` describes the benchmarks as they were run (the 1.0.0 text was out of date).

### Removed

- The unused v1 cost table (`cost_table.*`, `fit_cost.py`) and `choose_v2`, with their tests. The planner
  never called them. Early planning documents moved to `docs/archive/`.

## [1.0.0] - 2026-12-26

First release, tag `v1.0`.

### Added

- **Day 19:** Gate 3 reproduced on a second machine (AMD EPYC 7313, GCC 15.1): recall Δ 0.0000 on 6 points.
- **Day 19:** one-minute terminal demo (`docs/demo.gif`, `docs/demo.mp4`), recorded by `scripts/record_demo.py`.
- **Day 19:** paper search measured on 100,000 arXiv papers (`results/arxiv/`): recall@10 0.996 at
  0.31 ms unfiltered, 0.986–0.999 with filters.
- **Day 19:** `SearchStats::strategy` reports the strategy that ran (the planner's choice under
  `auto`); `vecdb search` and `paper_search` print it. `vecdb stats` prints live and deleted vector
  counts. `paper_search` prints the latency of each query and has an `--eval` mode (recall@10 and
  latency per filter against exact ground truth). `cli_smoke`: an end-to-end test of the `vecdb` and
  `paper_search` binaries. `scripts/arxiv/parquet_to_jsonl.py` for the login-free arXiv mirror.
- **Day 0 to 2:** repository skeleton and CI workflow (`.github/workflows/ci.yml`), brute-force
  search baseline, and Gate 0 on SIFT100k (exact match on the official SIFT1M data).
- **Day 3:** HNSW layout with stateless levels, visited-list pool, and `search_layer`.
  `MetadataStore` with filter AST evaluation, a differential test against brute force, and
  bitmap filter benchmarks.
- **Day 4:** HNSW insert with simple neighbour selection, back-links with shrink, and entry-point
  update. `graph_diag` tool. WAL format specification, `PosixEnv`, and `RecordingEnv` with tests.
  hnswlib SIFT100k reference script for recall comparison (recall@10 0.9861 at ef=100).
- **Day 5:** Heuristic neighbour selection (Algorithm 4) for connect and shrink. `graph_diag`
  writes results JSON with build time and peak RSS. CRC32C, `WalWriter` with `SyncPolicy`, and
  tests.
- **Day 6:** `WalReader` and `ReplayWal` (segment order, no LSN gaps, torn tail allowed only in the
  newest segment). `FaultInjectionEnv` with tests. `graph_diag --no-recall`. Profiling results
  (SIFT1M recall 0.981 at ef=100; an early 0.952 log came from a stale simple-selection binary).
- **Day 7:** `VecDB` v0 with WAL-then-apply, replay on `Open`, and poisoning after WAL failure.
  Gate 1 test.
- **Day 8:** Four filter strategies (pre, post, strict, permissive) with a search budget.
  Snapshots through `SectionWriter` and `SectionReader`, with save and load for `HnswIndex` and
  `MetadataStore`.
- **Day 9:** `Checkpoint`, snapshot retention, and recovery from the newest valid snapshot with
  fallback to older ones. `graph_diag --components` (union-find, average degree, directed
  reachability) and a sweep script.
- **Day 10:** AVX2+FMA kernels for L2, dot and cosine (9-10x the scalar kernel at d = 128 and 960).
  Kill -9 crash harness (`tools/crash_harness.cc`, `scripts/crash_loop.sh`) and the power-loss
  loop over `FaultInjectionEnv` (`tools/powerloss_loop.cc`): 500 + 20 kill -9 runs and 1,000 x 2
  power-loss runs, 0 violations.
- **Day 11:** Runtime SIMD dispatch (`VECDB_SIMD=scalar` override), NEON kernels for aarch64, inner
  product and cosine metrics end to end. End-to-end SIFT100k build 20.9 -> 13.9 s, QPS @ ef=100
  7,354 -> 9,612.
- **Day 12:** `vecdb` CLI (`create`, `insert`, `load-fvecs`/`build`, `search`, `delete`,
  `checkpoint`, `compact`, `stats`) with a filter-expression parser. `gate2` tool and
  `docs/GATES.md`. Gate 2 PASS on SIFT100k.
- **Day 13:** Writer mutex plus shared state lock with a writer-priority turnstile; deletes and
  `Compact()`; Day 13 sweep of 5 strategies x 3 regimes (`scripts/sweep_day13.sh`,
  `results/day13/`); parameter sweep (`results/param_sweep/`); `bench_threads` and `bench_sync`.
- **Day 14-15:** Planner v1 and `Strategy::Auto`, measured cost table (`fit_cost.py`), then
  planner v2 with a zero-distance-computation local probe, cached mean degree and a calibrated Pre
  cutoff (within 1.25x of the best fixed strategy at all 15 SIFT100k points).
- **Day 16:** Final benchmarks on SIFT100k and SIFT1M (`results/final/2026-12-20/`, 2,340 points),
  `final_bench.sh`, hnswlib and brute-force references, 1k-1M scaling table, README filled from
  the results. C API and ctypes Python wrapper. Snapshot corruption fuzz and WAL reader fuzz.
- **Day 17:** Gate 3 (`scripts/reproduce.sh`, `results/reference/`): reproduced on the same
  machine, recall delta 0.0000 on 6 points. arXiv embedding pipeline (`scripts/arxiv/`) and the
  `paper_search` demo tool (corpus not downloaded yet). MIT licence.
- **Docs:** METHODOLOGY, DURABILITY, DESIGN, ADRs 0002-0012, FR table, interview prep, demo script,
  integration report.

### Changed

- **Day 19:** WAL header version 2 records the metric, so a database without a snapshot refuses to
  open with the wrong one (ADR 0013). Version 1 segments still open; 0.1.0 binaries refuse version 2.
- **Day 19:** every chart uses one colour and marker per strategy (`scripts/plot_style.py`); a
  strategy that misses the recall target at some selectivity now shows a gap instead of a line.
- **Day 7:** The database is poisoned only on WAL I/O failure, not on a rejected record.
- **Day 4:** WAL format constant `kMaxAttrs` is fixed in the spec, and an invalid record is treated
  as corruption.

- **Day 12-16:** Permissive search that hits its budget now falls back to Pre-filter (Gate 2
  recall at s = 1 % went 0.77 -> 1.00).
- **Day 16:** Per-query filter bitset built with `roaring_bitmap_to_bitset` instead of element by
  element (was O(|S|), up to 4 ms/query at s = 100 % on SIFT1M; graph strategies up to 25x faster);
  planner skips the local probe when s is high; probe capped at 256 checks.

### Fixed

- The arXiv pipeline did not write the `ids.tsv` and `vocab.tsv` files that `paper_search` reads, and
  `paper_search` expected 2 attribute columns where the pipeline writes 4.
- Planner v1 chose from global selectivity only and was up to 10.6x slower than the best strategy
  on correlated and anti-correlated filters (fixed by planner v2).
- Writer starvation: `std::shared_mutex` prefers readers on glibc; added a writer-priority
  turnstile and paced the checkpointer in `ConcurrencyTest`.
- Truncating a torn WAL tail was not fsynced, so a second crash could bring the torn bytes back;
  `FaultInjectionEnv` now models truncate durability. Also: untrusted Roaring loads are validated,
  an empty newest WAL segment counts as clean, directory lock and clean-close sync added.
- SIFT1M recall 0.952 in an early log came from a stale simple-selection binary; correct value 0.981.

### Security

- None recorded in this range.
