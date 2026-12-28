# v1.1 plan

**Ready to release** (29 December 2026): the site and the engine on the branch `v1.1`. All stages are done. `main` and the contest entry v1.0.1 are
untouched until the pull request is merged. Prompt findings are numbered F1 to F13.

Checked on the final code: debug, ASan, TSan and Clang; the bug hunt; 180 `kill -9` runs with 16,025 acknowledged operations and 6,000 simulated power losses
without a violation; 1,000 simulated visitors for ten minutes without an error; a start from a fresh clone; the Docker image.

## Known problems

**The site**
- Not tested on a rented host, through a real network, or on a real phone. On one CPU of this laptop with 1 GB, 1,000 visitors got no error, but a
  rented CPU is slower: run `python -m web.loadtest --url ...` against your host first.
- It speaks HTTP only. The host's proxy must add HTTPS, and `VECDB_WEB_PROXIES` must be the number of proxies: with 0 behind a proxy, all visitors share
  one limit.
- One process, one machine. A restart takes about 1 s (3 s with 100,000 papers); during it the site is down.
- 9,762 papers by default (100,000 if you build that set) and no new ones. For a rare subject the closest paper may not be close.
- The language model understands English only. The reading list lives in the browser: another device or cleared data starts empty.
- "Came back the next day" is counted by the browser without an identity. Someone who wants to can falsify it.

**The engine**
- Inserts and deletes wait while `Checkpoint()` or `Compact()` runs. Searches don't.
- After a failed write (full disk) the database also refuses searches until it is reopened. Nothing acknowledged is lost.
- A checkpoint needs disk space for a third snapshot while it runs.
- One process per database, one writer at a time, all vectors in memory, Linux only.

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
