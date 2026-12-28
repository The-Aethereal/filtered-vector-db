# v1.1 plan

Status: **in progress**. Resume from this file and `git log v1.1`. Prompt findings are numbered F1 to F13.

## Resume here (paused 28 December 2026)

Stages 1 to 6 are merged into `v1.1` (pull requests 1 to 14). Pull requests 15 (README, interview guide) and 16 (site files) were waiting
for CI: merge them when green. Branch `test/purge` (this one) is stacked on 16 and has no pull request yet.

1. **Stage 7.** The purge lost 3 covered lines: `src/query/strategies.cc` 79 to 81, the local probe inside an `auto` search. Add a
   `FilterStrategies` test: `auto` with about 20 % passing and a small `ef`, check the result and that it matches a planner decision. Then
   `python3 scripts/coverage.py` must show at least 96.31 %.
2. `python3 scripts/mutation_check.py`: 23 mutants, each must be caught (5 of 5 so far). Fix the tests for any that survives.
3. Run the suite 20 times, half of them with other load; fill in the TO DO lines of `docs/TEST_PURGE.md`.
4. `check.sh debug` and `asan`, a Clang build, `tsan` (here only with `setarch x86_64 -R`), then the pull request for `test/purge`.
5. **Site, not checked yet:** `./run_site.sh` from a fresh clone; the light theme; the new section "What annoys people" in a browser; one
   more ten-minute load test with the final code; rebuild the Docker image.
6. The "about 9 %" before-value for names in pull request 12 used slightly different questions than the 71 % after it: measure it again with
   the same questions (search without `_exact`) and correct the pull request.
7. CHANGELOG: date and heading for 1.1.0. Then "ready to release" at the top of this file with the known problems, and the pull request
   `v1.1` -> `main`, left open. Then the final report.

Outside the repository, on the same machine: `~/work/v11/` holds `verify.sh <commit> <label> <gcc|clang> <preset>`, `gt.sh`, `cov.sh`, the
v1.0.1 reference build (`base`), its measurements (`tmp`) and `reviews_evidence.md`. The 100,000 papers are in `~/work/arxiv/d100k`, the built site
data in `web/var/full` (not in git). Pushing needs `. ~/work/v11/env.sh` first.

## How work moves through the code

**Insert.** `VecDB::Insert` (`src/db/db.cc`): `writer_mutex` → validate → `WalWriter::Append` and fsync
(`src/storage/wal_writer.cc`) → exclusive `state_mutex` → `HnswIndex::insert` (`src/index/hnsw.cc`),
`MetadataStore::put` (`src/meta/metadata_store.cc`), id maps, live bitmap → ack.

**Filtered search.** `ParseFilter` (`src/meta/filter_parse.cc`) → `VecDB::Search`, shared `state_mutex` →
`MetadataStore::eval` gives the exact set of passing nodes (`filter_eval.cc`) → `search_filtered`
(`src/query/strategies.cc`) → for `auto`, `probe_local` and `Planner::Plan` → pre, post, strict or permissive →
node ids become user ids.

**Crash recovery.** `VecDB::Open` → `LOCK` → settings (`src/db/settings.cc`) → newest snapshot that loads
(`src/storage/snapshot.cc`; a corrupt one becomes `*.bad`) → `ReplayWal` for newer records, torn tail cut
(`wal_reader.cc`) → a new WAL segment. If a snapshot fails, the older one and its log are used.

## Rules that must never break

1. Log before apply. An ack under `EveryRecord` means fsynced.
2. Lock order: `writer_mutex`, then `state_mutex`. No fsync, snapshot or rebuild while `state_mutex` is held exclusively. Only
   the holder of `writer_mutex` changes the state.
3. A failed append or fsync is never retried: it poisons the database until it is reopened.
4. Old files are deleted last, after the new snapshot, its rename and the new log segment are durable. The two newest
   snapshots stay, with every log segment the older one needs.
5. A bad record in the middle of the log is an error, never skipped. LSNs have no gaps and are never reused.
6. What an older version wrote still opens and gives the same results.

## Checklist

Stage 2, settings and CLI
- [x] F1 CLI cosine databases in Python · F2 engine owns its settings · F3 attribute names · F4 `--help`

Stage 3, website
- [x] F11a search statistics, `ef` and settings in C and Python (F10) · F13 limit on `k`
- [x] sample dataset, embedding without PyTorch · HTTP API, limits, error messages
- [x] interface: first screen, examples, strategy comparison, find similar, how it works, limits
- [x] getting-started steps and daily set · next-day return, counted without identifying anyone
- [x] Docker, deployment notes · load test (1,000 users, 10 minutes): no errors, 95 % of searches under 12 ms

Stage 4, bug hunt
- [x] `docs/BUG_HUNT.md`: API, CLI, C, Python, site; kill, full disk, double open, search against exact scan

Stage 5, competitors
- [x] `docs/COMPETITOR_REVIEWS.md` · one pull request per shared complaint · section on the site

Stage 6, 10x and engine
- [x] profile the path a user waits for (F12), then the engine: 8.8 s -> 4.8 ms per question
- [x] F5 delete · F6 ranges · F7 searches during checkpoint and compaction · F8 automatic both · batch insert
- [x] F9 planner on clustered data · all of it in C and Python (F11b)

Stage 7, tests
- [ ] keep, speed up, merge or delete each test; coverage and mutation proof; 20 runs, also under load

Last: README, INTERVIEW_PREP, CHANGELOG, format documents; pull request `v1.1` → `main`, left open.

## Getting-started steps and the principle behind each

| Step | Principle |
|---|---|
| 1. Click an example search | quick first win, no typing |
| 2. Narrow it by year or topic | competence: the visitor sees their own change work |
| 3. Save a paper to the reading list | ownership: a small effort put into something of theirs |
| 4. Pick a topic to follow | commitment, and it makes step 5 personal |
| 5. Tomorrow: five papers from that topic | open loop that closes the next day |

Steps 1 to 4 fill a progress bar. The daily set is chosen by date from the same dataset, and the page says so: it never
calls a paper "new". Everything stays in the browser.

## Corrections to the prompt

- F2 is wider than stated: `Compact()` also rebuilt the graph with the caller's `M`, even after a checkpoint.
- F7 and F5 were reproduced here (20 threads, WSL2): compaction stalls a search for 10.0 s, a checkpoint for 0.22 s; a
  delete takes 0.43 ms with 40,000 distinct values against 0.0014 ms with 10; replay 7.9 s against 0.10 s.
- `AGENTS.md` asks for `dayNN-X` commit messages and pushes to `main`; the prompt's branch and pull request rules win.
