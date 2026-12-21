# Demo video script (Day 19)

Target length: 4:30 (hard limit 5:00 for this script; the roadmap allows up to 10 minutes, we use less).
Presenters: **A** = index and query, **B** = storage and durability.
Slide deck outline: `docs/SLIDES_OUTLINE.md`.

## Status of the commands (read before recording)

Every command below uses a flag or binary that exists in the tree (flags checked against the argument parsers in `tools/`). The only segment that cannot be recorded yet is the paper-search demo, which needs the arXiv data (`docs/arxiv_dataset.md`).

| Segment | Tool | Status |
|---|---|---|
| Build and tests | `cmake --preset release`, `cmake --build --preset release`, `ctest --preset release` | exists (CMakePresets.json) |
| Fetch data | `./scripts/fetch_sift.sh` | exists (`DATA_DIR` env var) |
| Recall vs brute force | `graph_diag --dataset sift100k ... --out`, `scripts/hnswlib_ref.py --dataset sift100k ...` | exists (needs `pip install hnswlib`; referee only) |
| Filter strategies and knee | `bench_filtered --regime indep --t ... --strategy ...`, `graph_diag --components` | exists |
| Crash test (kill -9) | `crash_harness`, `scripts/crash_loop.sh` | exists (exit 0 = PASS) |
| Durability gate | `gate1 --dataset sift100k --sync every` | exists (exit 0 = PASS) |
| Snapshot load time | `graph_diag --dataset sift1m --load-snapshot <file>` | exists |
| CLI | `vecdb load-fvecs`, `vecdb search --filter ... --strategy auto` | exists |
| Paper-search demo | `paper_search` (C++), `scripts/arxiv/ask.py` | code exists; **needs the arXiv data** (download, select, embed): not done yet. Cut the segment or record it only after the data exists |

## Timeline

| Time | Presenter | Segment | On screen |
|---|---|---|---|
| 0:00–0:25 | A | Problem statement | Title slide, then slide 2 (problem) |
| 0:25–0:55 | A | Architecture | Slide 3 (layers) and slide 4 (write path vs search path) |
| 0:55–1:25 | A | Build and tests green | Terminal: build, `ctest` summary line |
| 1:25–2:00 | A | Recall = hnswlib on SIFT100k | Terminal: `graph_diag` output, then the recall table |
| 2:00–2:40 | A | Filter strategies and the percolation knee | Terminal: one `bench_filtered` run; then slide 7 with the knee plot |
| 2:40–3:00 | B | Handoff and durability model | Slide 5 (WAL then apply, ack after fsync) |
| 3:00–3:40 | B | kill -9 crash test: 0 lost acked records | Terminal: crash harness summary line |
| 3:40–4:00 | B | Snapshot load time | Terminal: `graph_diag --load-snapshot` output line with load time and peak RSS |
| 4:00–4:20 | A | Paper-search demo | Terminal: `paper_search.py` filtered and unfiltered query, strategy name printed |
| 4:20–4:30 | A + B | Closing: results chart and what we learned | Slide 10 (results chart), slide 11 (lessons) |

Total: about 4:30. If a live segment fails, switch to the recorded clip of that segment (record every terminal segment twice).

## Segments in detail

### 0:00–0:25 Problem statement (A)

**Say:** Vector search finds nearby embeddings fast. Real queries also say "only papers from 2020 on, category cs.LG". Doing the filter after the search can return nothing; doing it before can cost a full scan. We built a vector database that handles both, and that does not lose acknowledged writes after a crash.

**Viewer sees:** the title slide, then the problem slide with one example query.

### 0:25–0:55 Architecture (A)

**Say:** Seven modules, layered. The index knows nothing about files. Writes go right first: log and fsync, then apply to memory. Searches go left through a planner that picks one of four filter strategies.

**Viewer sees:** slide 3 (module layers from `docs/ARCHITECTURE.md`), then slide 4 (write path: WAL append, fsync, ack; search path: planner, strategy).

### 0:55–1:25 Build and tests green (A)

**Commands (on screen, pre-typed):**

```bash
cmake --preset release
cmake --build --preset release -j
ctest --preset release --output-on-failure
```

**Viewer should see:** the build finishing without warnings (`-Werror` is on), and the last `ctest` line reading `100% tests passed, 0 tests failed out of N`. Do not scroll past the summary line.

### 1:25–2:00 Recall equals hnswlib on SIFT100k (A)

**Setup before recording:** `./scripts/fetch_sift.sh` already run; `DATA_DIR` points at the folder with `sift/`.

**Commands:**

```bash
./build/release/graph_diag --dataset sift100k --M 16 --efc 200 \
  --ef 10,50,100,200 --queries 1000 --k 10 --out results/graph_diag_sift100k.json
# same M and efC in hnswlib, same queries:
python3 scripts/hnswlib_ref.py --dataset sift100k --M 16 --efc 200 --ef 10,50,100,200
```

**Viewer should see:** the level histogram, the mean and max degree on level 0, and one recall@10 line per `ef`. The point to land: our recall@10 at ef=100 is 0.9958, identical to hnswlib at the same M and efC (use efC 200, the project default; run both sides with the same value). Put the two numbers side by side on the screen; do not say "close" without the numbers.

### 2:00–2:40 Filter strategies and the percolation knee (A)

**Commands:**

```bash
./build/release/bench_filtered --dataset sift100k --regime indep --t 10 \
  --queries 1000 --strategy strict --ef 100 --out results/strict_indep_t10.json
# repeat with --strategy pre, post, permissive; then vary --t
```

**Viewer should see:** JSON with `recall`, `qps`, `mean_dc` (distance computations) and `budget_hit_rate` for one point. Explain the four strategies in one sentence each: pre computes exact distances over the matching set; post searches then drops; strict and permissive walk the filtered graph.

**Then:** slide 7 with the recall-vs-selectivity plot. Point at the knee: below about 1/d-bar selectivity, strict traversal collapses because the matching nodes split into small components. Say that 1/d-bar is a rough guide, not a law. The planner falls back to pre-filter when the permissive budget is hit; mark budget-hit points on the plot.

**Then, the percolation numbers:**

```bash
./build/release/graph_diag --dataset sift100k --components --regime indep --t 1,10,100,500 --M 16 --efc 200
```

**Viewer should see:** components, largest-component share and directed reachability per selectivity. Land the numbers from the README table (d-bar = 19.75; at 10 % the largest component is 81 %, reachable from the entry 52 %, strict recall 0.59).

Optional, to show the planner: `vecdb search --dir /tmp/db --query-file data/sift/sift_query.fvecs --row 0 --k 10 --filter "category = 3 AND day BETWEEN 0 AND 89" --strategy auto` after a `vecdb load-fvecs` (see the README CLI block).

### 2:40–3:00 Handoff and durability model (B)

**Say:** The index is in memory. Durability comes from the write-ahead log. Insert appends a record, fsyncs, and only then returns OK. A record that was acknowledged is on disk. Recovery replays the WAL from the newest valid snapshot.

**Viewer sees:** slide 5 (WAL record, fsync, ack, replay).

### 3:00–3:40 kill -9 crash test: 0 lost acked records (B)

**Setup:** a temp directory on local disk, not `/mnt/c`.

**Commands:**

```bash
./build/release/crash_harness --runs 20 --dim 16 --seed 1 --dir /tmp/crashdemo --max-ms 2000 --min-ms 50
# full evidence run (500 at dim 16 + 20 at dim 128): scripts/crash_loop.sh
```

The harness does, in order:

1. starts a child that inserts vectors with deterministic ids and prints each acked id,
2. sends SIGKILL after a random 50 to 2000 ms,
3. reopens the database and checks every acked id is present with the exact vector,
4. runs a search and one more insert, then kills again.

**Viewer should see:** the summary line `crash_harness: runs=20 ... violations=0 ... -> PASS`. Quote the README numbers for the full run: 500 + 20 runs, 114,131 acked ops, 0 lost, 0 phantom. Say out loud: passing kill -9 tests does not prove fsync placement. The power-loss loop over FaultInjectionEnv does that (1,000 runs x 2 sync policies, 0 violations; `./build/release/powerloss_loop`, flags in `tools/powerloss_loop.cc`).

**Optional second check:** the `gate1` durability check (reopen without checkpoint, identical ids and order):

```bash
./build/release/gate1 --dataset sift100k --dir /tmp/gate1db --queries 1000 --sync every
echo "exit=$?"   # 0 = PASS
```

Viewer should see `PASS` and `exit=0`. Say that this is a replay check (reopen without a checkpoint gives identical results), complementary to the kill -9 run.

### 3:40–4:00 Snapshot load time (B)

**Commands:**

```bash
./build/release/graph_diag --dataset sift1m --data-dir "$DATA_DIR" --save-snapshot /tmp/snaps
ls -lh /tmp/snaps            # note the snap-<lsn>.bin file name
./build/release/graph_diag --dataset sift1m --data-dir "$DATA_DIR" \
  --load-snapshot /tmp/snaps/snap-<lsn>.bin
```

**Viewer should see:** the file size from the save step and, from the load step, the load time and peak RSS printed before queries run. Then the recall line, which must match the pre-save recall.

**Note:** the SIFT1M numbers come from the laptop (WSL, 7.6 GB RAM). If the run does not fit in memory, show the SIFT100k load instead and say so on screen.

### 4:00–4:20 Paper-search demo (A)

**Needs the arXiv data first** (`docs/arxiv_dataset.md`: download, `scripts/arxiv/select_subset.py`, `embed.py`, then `paper_search --build`). Do not record this segment until that exists.

**Commands:**

```bash
build/release/paper_search --build --data data/arxiv/d100k --db /tmp/papersdb --attrs category,year --metric cosine
python3 scripts/arxiv/ask.py "graph neural networks for molecules" --db /tmp/papersdb --data data/arxiv/d100k \
  --filter "category=cs.LG year>=2020"        # prints unfiltered and filtered results (compare mode is the default)
```

**Viewer should see:** the same query twice. Titles change in the filtered run; the output prints the requested strategy and the search statistics (VecDB does not expose the strategy the planner picked). Filtered results are all from 2020 or later and in cs.LG.

### 4:20–4:30 Closing (A and B together)

**Say:** A reads the chart: recall matches hnswlib across `ef`, and the filter sweep shows where strict traversal breaks. B reads the durability result: zero acked records lost across the kill -9 runs, and the snapshot loads in the time shown.

**Viewer sees:** slide 10 (results chart: recall@10 vs QPS for our index and hnswlib, plus the filter sweep as small multiples) and slide 11 (what we learned, three bullets).

## Recording checklist

- Terminal font at least 16 pt; 100-column window; prompt shortened to `$`.
- Pre-run every command once so caches are warm; record the second run.
- Keep all `--out` paths under `results/`, and commit the JSON that the chart uses.
- No file paths with usernames on screen; use `DATA_DIR=~/data`.
- Upload with link-sharing set so the video opens without a permission request; link it in the README.
- Read the script aloud once against a timer before the final take.
