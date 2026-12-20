# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project aims to follow [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

This changelog was reconstructed from `git log --oneline` on Day 20. Entries are grouped by
roadmap day. Days 0 to 2 (skeleton, CI, brute force, Gate 0) have no commits on this branch,
so those entries come from the status logs (`docs/status/B.md`) and should be checked against
the full history.

## [Unreleased]

Target: v1.0 (see `docs/RELEASE_CHECKLIST.md`). Version string in `include/vecdb/version.h`
is still `0.1.0`.

### Added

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

### Changed

- **Day 7:** The database is poisoned only on WAL I/O failure, not on a rejected record.
- **Day 4:** WAL format constant `kMaxAttrs` is fixed in the spec, and an invalid record is treated
  as corruption.

### Fixed

- None recorded in this range.

### Security

- None recorded in this range.
