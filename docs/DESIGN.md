# DESIGN

A filtered vector database in C++20: HNSW for approximate nearest-neighbour search, Roaring bitmaps for metadata filters, a write-ahead log plus snapshots for durability. This document explains how it is built and why. It describes the code as of v1.1 (all of it implemented; measured results are in the README, see Section 12). The frozen interfaces are in `docs/ARCHITECTURE.md`, the byte layouts in `docs/wal_format.md` and `docs/snapshot_format.md`.

The question the project exists to answer: when a query carries a metadata filter, which of four strategies (pre-filter, post-filter, strict traversal, permissive traversal) is cheapest at a given recall, as a function of filter selectivity and of how the filter correlates with the vector space?

## 1. Architecture

### 1.1 Modules

Seven modules, layered so that the index knows nothing about files and storage knows nothing about graphs. Only `db/` sees everything.

| Module | Owns | Depends on |
|---|---|---|
| `core/` | `Status`/`Result`, ids, aligned allocation, RNG (splitmix64), little-endian byte helpers | none |
| `distance/` | L2 (squared), negative dot, cosine kernels; scalar, AVX2+FMA and NEON kernels with runtime dispatch (`detect_simd`, `VECDB_SIMD=scalar` to force scalar) | core |
| `index/` | `HnswIndex`, `BruteForce`, visited-list pool, `SearchStats` | core, distance |
| `meta/` | schema, per-attribute columns, inverted Roaring bitmaps, filter AST and evaluator | core, CRoaring |
| `storage/` | `Env` (+ `PosixEnv`, `RecordingEnv`, `FaultInjectionEnv`), CRC32C, WAL writer/reader, generic snapshot sections | core |
| `query/` | the four filter strategies behind one signature; planner v2, zero-DC local probe and cost table | index, meta |
| `db/` | `VecDB` facade: open/recover, insert, remove, search, checkpoint, compaction | everything |

Two boundaries matter most:

* **Index vs. storage.** `HnswIndex::save(SectionWriter&)` and `load(SectionReader&)` write numbered, checksummed byte sections. Storage never learns what a neighbour list is; the index never opens a file. This is what lets the snapshot code be tested with fake sections and the graph code be tested with no disk.
* **Everything touches disk through `Env`.** One virtual interface (LevelDB style: `NewWritableFile`, `Sync`, `Rename`, `SyncDir`, `Truncate`, ...). Production uses `PosixEnv`; tests substitute `RecordingEnv` (logs calls, so fsync ordering can be asserted) and `FaultInjectionEnv` (simulates power loss). Durability is therefore testable without root, without a VM and without real power cuts.

### 1.2 Write path

`Insert`: validate (dimension, attribute ids sorted and in schema) -> reject `AlreadyExists` if the id is live -> append the WAL record -> `Sync` according to `SyncPolicy` -> apply to metadata and index -> acknowledge. The ack means "logged": recovery can always rebuild what was acknowledged. `Remove` follows the same path; an unknown or already-deleted id returns `NotFound` before anything is logged. A deleted id may be re-inserted and gets a new `NodeId`.

Internally every vector is a dense `NodeId` (u32, the row in every array); the external `VecId` (u64) is mapped by `id_to_node` (live ids only) and `node_to_id` (every node, live or tombstone). Deletes are tombstones: the node leaves the `live` bitmap but stays in the graph, so graph traversal still works through it; queries mask with `live`. Tombstones are reclaimed by `Compact()`, which rebuilds the index next to the old one: searches go on, writes wait.

**Poisoning.** Any WAL `Append` or `Sync` error, or a failure applying an already-synced record, poisons the DB: every later call returns that error until reopen. A failed fsync is never retried (after a failed `fsync` the kernel may have dropped the dirty pages and a retry can succeed without the data being on disk, the "fsyncgate" problem). On reopen, recovery either truncates the torn tail or replays the record that did make it.

### 1.3 Read path

`Search(q, k, filter, strategy)` evaluates the filter to a Roaring bitmap (intersected with `live`), reads exact selectivity `s = |S| / n` from the bitmap cardinality, and runs one of the four strategies (Section 5). `Strategy::Auto` is resolved by the planner (Section 6); an explicit strategy is routed straight to the strategies module.

### 1.4 Recovery path

`Open` runs the storage path in reverse: try the newest snapshot; if it fails to load (bad CRC, truncated, wrong magic) rename it to `*.bad` (so retention never counts it) and try the previous one; finally fall back to "no snapshot, replay the whole WAL from LSN 1". After a snapshot loads, `ReplayWal` applies every record with `lsn > snapshot.last_lsn`, in segment order, truncates an accepted torn tail, and a fresh segment is started at `last_lsn + 1`. If a snapshot loads but the replay after it fails, the next older snapshot is tried; the DB fails to open only if every route fails (it never silently drops acknowledged records).

## 2. HNSW data layout

The graph (`index/hnsw.h`) is a struct of arrays, not an object per node:

* `vecs_`: n x dim floats, row-major, 32-byte-aligned allocation (`AlignedAllocator`) so SIMD loads are aligned.
* `levels_`: one byte per node.
* `level0_`: **one flat `uint32_t` array, stride `1 + M0`**. Node `i` owns `level0_[i*(1+M0) .. (i+1)*(1+M0))`: slot 0 is the neighbour count, slots 1..M0 are neighbour ids, unused slots are zero.
* `upper_`: per node, levels 1..L, each `(1 + M)` slots, in a small vector (most nodes have none; with M = 16 the expected level is about 0.36, so ~94% of nodes live only at level 0).

Why flat with a fixed stride at level 0:

1. **One cache-friendly lookup.** Level 0 holds every node and takes nearly all the distance computations. With a fixed stride the neighbour list of `id` is at `id * (1 + M0)`: no pointer chase, no per-node allocation, and the count is on the same cache line as the first ids.
2. **Memory is predictable.** Total memory is O(N * (D + M0)): `4*D` bytes per vector plus `4*(1+M0)` bytes of links. At D = 128, M0 = 32 that is 512 + 132 bytes per node.
3. **Snapshots are bulk copies.** The array is written exactly as it is in memory (section 102), so save and load are a few `memcpy`s rather than a graph walk. Zero-filled unused slots make the output byte-for-byte deterministic, which the snapshot tests rely on.
4. **Trade-off accepted:** nodes with fewer than M0 neighbours waste slots. Measured mean level-0 degree on SIFT100k is d̄ = 19.75 of 32, so about 40% of the stride is padding. We accept this for simplicity; the alternative (offset table plus packed lists) would be a harder in-place update path because back-links grow lists.

Upper layers are tiny (the graph shrinks geometrically), so they use the simple per-node vector and are flattened with an offsets table only in the snapshot (sections 103-104).

### 2.1 Stateless level assignment

A node's level is a pure function of `(seed, NodeId)`:

```
x = splitmix64(seed ^ node);  u = ((x >> 11) + 1) * 2^-53   // u in (0, 1], ln(0) cannot happen
level = min(floor(-ln(u) * mL), kMaxLevel),  mL = 1/ln(M),  kMaxLevel = 16
```

The textbook algorithm draws levels from a stateful RNG, so a node's level depends on how many draws happened before it. For a database that rebuilds from a log that is a trap: a live build, a WAL replay and a snapshot-plus-replay would all have to consume the RNG in exactly the same order, including draws for inserts that failed validation. With a hash, the level is a function of the node id alone: replay after a crash gives every node the same level it had before, a snapshot does not need to store RNG state, and tests can compute the expected level without building anything. The cost is that levels are only as random as splitmix64, which is more than adequate here. Levels are capped at 16 so a corrupt snapshot cannot request absurd allocations (the loader checks the cap).

### 2.2 Search

Insert and search follow Malkov and Yashunin: a greedy descent with `ef = 1` through the upper layers, then a beam search (`search_layer`, Algorithm 2) at the target layer with a candidate heap and a result heap. Visited sets come from a pool of generation-stamped arrays (`visited_pool.h`), so clearing is O(1) per query. Ties break by `NodeId` so results are deterministic. Complexity: build is about O(N log N * efC * D), query about O(log N * ef * D) in practice, memory O(N*(D + M0)).

## 3. Neighbour selection: simple vs. heuristic

When a new node connects, and when a neighbour's list overflows after a back-link, we must pick M of the candidates. Two options:

* **Simple selection** (Algorithm 3): keep the M nearest.
* **Heuristic** (Algorithm 4): scan candidates nearest-first and keep candidate `c` only if it is closer to the base point than to every neighbour already kept. A candidate that is nearer to an already chosen neighbour can be reached through that neighbour; skipping it leaves room for a candidate in another direction.

The implementation is `select_heuristic` (no `extendCandidates`, no `keepPrunedConnections`, as in hnswlib). It is used both when linking a new node and when shrinking an overflowing list in `add_backlink`. Using the heuristic for connecting but simple selection for shrinking is a common bug that silently erodes the long edges; we use the heuristic in both places.

Why it matters, with our measurements:

* On **clustered** data, simple selection plateaued at recall about **0.87** no matter how large `ef` was, because near neighbours all lie inside one cluster, the M nearest are all intra-cluster, and no edge leaves. The heuristic reached **1.0**: it keeps a few long edges between clusters because a far candidate is not "closer to a kept neighbour" than to the base.
* On **SIFT100k** (efC = 200, M = 16, M0 = 32) the heuristic build matches hnswlib: recall@10 = 0.9958 at ef = 100 (the simple-selection build had given 0.9861), mean level-0 degree d̄ = 19.75. hnswlib is used only as an external reference in a Python script (`hnswlib_ref.py`), never in the engine.
* SIFT1M: recall@10 = 0.981 at ef = 100 (0.9958 at ef = 200).

The heuristic also prunes: the average degree is well under M0 (19.75), which has a direct consequence for filtered traversal (Section 5.3).

## 4. Metadata and filters

`MetadataStore` keeps, per attribute, a **column** (`NodeId -> uint32 value`, used for post-filter checks) and an **inverted index** (`value -> Roaring bitmap of NodeIds`). A filter is a small AST (`Eq`, `In`, `Range`, `And`, `Or`, `Not`, shared-pointer nodes, copyable, built once per query). `eval(expr, live)` turns it into a bitmap by bitmap algebra: `Eq` is a lookup, `In` and `Range` are unions of value bitmaps (a range over many distinct values scans the column instead, `eval_range`), `And`/`Or` are bitmap intersections and unions, `Not` is a difference against `live`.

Why Roaring bitmaps:

* **Exact selectivity for free.** `bitmap.cardinality()` is `|S|` with no sampling or estimator. The planner can use the true `s`, not a guess. This is the reason we did not use a histogram.
* **Fast set algebra** over dense and sparse sets alike (array/bitmap/run containers per 65,536-id chunk).
* **One representation for all four strategies.** Pre-filter iterates it; traversal tests membership in O(1)-ish; post-filter checks it on the results.

Snapshots store the inverted index as Roaring portable bytes (section 202), so reload does not re-derive it. The WAL stores raw `(attr_id, value)` pairs per insert; bitmaps are rebuilt by replay.

## 5. Filtered search

### 5.1 The four strategies

All four share one signature (`search_filtered(strategy, index, q, k, ef, passing, stats, alpha, budget)`), return `min(k, |S|)` results nearest first, and never return a failing node.

| Strategy | What it does | Cost in distance computations |
|---|---|---|
| **Pre** | iterate the bitmap, compute exact distances, keep a top-k heap | about `|S|`; recall is exactly 1.0 |
| **Post** | unfiltered HNSW with enlarged `ef' = min(2048, max(ef, alpha*k/s))`, then drop failing nodes | about `ef'` (grows as `s` shrinks) |
| **Strict traversal** | level-0 search that only visits neighbours that pass; no distance is spent on failing nodes; upper layers unfiltered; the level-0 entry is expanded even if it fails | proportional to `ef` times the passing degree |
| **Permissive traversal** | expands every neighbour, only passing nodes enter the result set; stops when the result set holds `ef` passing nodes and the nearest unexpanded candidate is worse, or when `max_dist_comps` is hit | about `ef / s`, capped by a budget (default `2*|S|`; the cap is what keeps it from degrading past pre-filter) |

If Post, Strict or Permissive return fewer than `min(k, |S|)` results, the search falls back to Pre and sets `stats.fallback`; a budget stop sets `stats.budget_hit`. Both are reported so a benchmark can mark exactly where a strategy gave up. Pre's cost is independent of the graph, which makes it the correct floor at tiny `s`; at `s = 100%` all four must equal the unfiltered result (tested).

### 5.2 Why traversal can break: percolation

Strict traversal moves only through passing nodes. Think of the level-0 graph, keep each node independently with probability `s`. A node with `d̄` neighbours keeps about `s * d̄` passing ones. This is a percolation problem:

* While `s * d̄` is well above 1, the passing nodes form one giant connected component and a greedy search can reach most of them.
* Near `s * d̄ ≈ 1` there is a knee: the giant component dissolves into many small islands. A search lands in one island and cannot cross to the others, so strict recall falls off a cliff.

The relevant `d̄` is the *measured* mean level-0 degree, not M0. The heuristic prunes, so `d̄ = 19.75` on SIFT100k, not 32. The prediction: the knee sits near `s ≈ 1/d̄ ≈ 5%` (with `d̄ = 32` it would have been about 3%). The practical lesson is that the knee moves with the build parameters: a pruned graph breaks earlier than an unpruned one.

Two refinements, both measured by `tools/graph_diag --components` (run on SIFT100k, Section 12): connected components of the passing-induced subgraph by union-find (which ignores edge direction), and **directed reachability** from the entry point (which is what a search actually follows, and therefore what predicts strict recall). Correlated filters (passing nodes cluster in vector space) break later than the independent-random model; anti-correlated ones break earlier. A small synthetic test already shows the effect: strict recall 0.35 at s = 10% on clustered data (islands), recovering to >= 0.9 at 30%.

### 5.3 Consequence for strategies

Pre-filter wins at small `s` (a few hundred to a few thousand vectors, exact and cheap). Past the knee strict traversal is cheap and accurate. Between them is the regime the project exists to measure: strict has islanded, pre is still too expensive, and permissive (which pays for visiting failing nodes but crosses islands through them) or an enlarged post-filter is the right tool. The crossover points are measured on SIFT100k and SIFT1M with independent, correlated and anti-correlated filters (README, `results/final/2026-12-20/summary.md`).

## 6. Planner

**Implemented (planner v3, `src/query/planner.{h,cc}`, `local_probe.{h,cc}`).** Inputs: exact selectivity from the bitmap (`|S|`, `n`), the cached mean level-0 degree d̄, `k`, `ef`, and a **local probe**: a check of the query's level-0 neighbourhood against the bitmap that costs zero distance computations (capped at 256 membership checks, skipped when `s >= post_min_s`, because Post self-corrects through its Pre fallback). The probe sees correlation that global `s` cannot: with correlated filters the passing degree stays high far below `s ≈ 1/d̄`, with anti-correlated filters it is near zero. Rules in order, calibrated on the Day 13 SIFT100k sweep: Pre when `|S| <= max(k, ef*d̄)`; Post when `s >= 0.3` (most neighbours pass); Pre when the probe says the passing share near the query is under a quarter of the global `s` (anti-correlated); strict when `s_eff * d̄ >= 4` and matches are at least twice as dense near the query as overall (`s_eff` is the probed local share; ADR 0018); Pre when `|S| <= 6 * ef * d̄` (a scan is about 3.5x cheaper per vector than random graph distance computations); Post when `s >= 0.15` and it costs less than a scan (checked before the previous rule); otherwise permissive with budget `|S|/2`, where a budget hit falls back to Pre. Constants come from measured cost tables, not theory (the knee depends on the graph and the filter correlation).

History, because it is the interesting part: **planner v1** used global selectivity only and was 3.9x to 10.6x slower than the best fixed strategy on correlated and anti-correlated filters (`results/day13/planner_fit_v1.md`). **v2** is within 1.25x of the best fixed strategy at all 15 SIFT100k points (`results/day13/planner_v2.md`) and within 0.75-0.98 of it on SIFT1M, up to 152x faster than brute force (`results/final/2026-12-20/summary.md`).

## 7. Durability

### 7.1 WAL format (`wal-<first_lsn:020>.log`)

One segment per checkpoint interval. All integers little-endian, written field by field (never `memcpy` of a struct). Header (32 bytes): magic `VDBWAL01`, version u16, metric u16, `dim` u32, `first_lsn` u64, a CRC of the attribute names, header CRC32C. Dimension, metric and attribute names must match `Options` or open is refused; versions 1 and 2 (28 bytes) record less and still open (ADR 0013, 0014). Each record is a 9-byte header (`payload_len` u32, `crc` u32, `type` u8) plus a payload: Insert = `lsn, id, vector (dim x f32), n_attrs u16, n_attrs x (attr_id u16, value u32)`; Delete = `lsn, id`. The CRC32C (Castagnoli) covers everything in the record except itself, including the length, so a flipped length bit is detected. LSNs start at 1, increase by exactly 1 per record, continue across segments and are never reused, not even after a torn tail is truncated. `kMaxAttrs = 16` is a format constant because the reader only knows `dim`, not the schema.

### 7.2 Reader rule: torn tail vs. corruption

The reader must distinguish two things that look alike: a crash in the middle of the last write (expected, harmless, unacked) and damage in the middle of the log (data loss that must not be hidden). The rule, applied at each record offset:

1. Fewer than 9 bytes left: torn tail.
2. `payload_len` above the legal maximum: corruption, unless fewer than a maximal record's bytes remain to EOF (then the payload is simply short: torn). This stops one flipped length bit from turning 995 good records into a "torn tail" that would be silently truncated.
3. CRC-valid but semantically invalid record (unknown type, wrong length for its type, unsorted attrs, LSN not previous + 1): corruption, even at EOF. A crash cannot produce a record whose CRC matches, so a valid CRC with bad content is damage.
4. Short or bad-CRC record: torn tail only if it is the last thing in the file (reaches EOF, or only zero bytes follow, i.e. the file was extended but not written). A bad record with any non-zero byte after it is corruption: refuse to open, report the offset. A record in the middle is never skipped.

Before accepting a torn tail the reader also checks that the non-zero tail fits in one maximal record and that no CRC-valid record with a higher LSN is hidden in it. A torn tail is allowed only in the newest segment; an older segment with a bad ending is corruption. An accepted torn tail is truncated to `valid_bytes` before appending. An empty or all-zero newest segment (header never fully written) means nothing in it was acked: it is deleted and the directory synced.

Why so strict: truncating at the first bad record would be simpler, but it turns real corruption into silent loss of every later acknowledged record. Failing loudly is the correct behaviour for a database.

### 7.3 fsync rules

* A new WAL segment: write header, `Sync`, `SyncDir`; only then may a record in it be acknowledged (otherwise the file might not exist after a power cut even though its contents were synced).
* `SyncPolicy::EveryRecord`: fsync before ack, so ack implies durable. `EveryN` / `None`: ack implies applied; up to N-1 acknowledged records may be lost on power loss, never on `kill -9` (the bytes are in the kernel page cache). Checkpoint always syncs the WAL first, so a snapshot never covers a record that is not in a WAL file.
* A failed `Sync` or `Append` poisons the DB; the sync is not retried.
* `RecordingEnv` logs every call, and tests assert the order call by call.

### 7.4 Snapshots (`snap-<last_lsn:020>.bin`)

A snapshot is a header (magic `VDBSNAP1`, version, section count, `last_lsn`), a section table (`id, crc32c, offset, size` per section), a table CRC, then raw sections. Sections hold the HNSW arrays (levels, level-0 array, upper offsets and lists, vectors), the metadata schema, columns and inverted bitmaps, and the DB id map and live bitmap (ids 301, 302). Arrays are written as they are in memory, so output is deterministic. `open` verifies magic, version, table CRC, ascending ids, contiguity and that the last section ends exactly at EOF; `read` verifies each section's CRC.

Write protocol: write `snap.tmp` -> `Sync` -> `Close` -> `Rename` to the final name -> `SyncDir`. Without the first sync a rename can make a half-written file visible after power loss; without the final `SyncDir` the rename itself can be lost. A crash at any point leaves either the old state or the complete new snapshot; a stray `snap.tmp` is ignored.

### 7.5 Checkpoint, retention, fallback

`Checkpoint`: (1) sync the WAL; (2) write the snapshot (failure here leaves the WAL valid and the DB usable); (3) start a new WAL segment at `last_lsn + 1` (failure poisons, since the WAL state is uncertain); (4) only now delete what retention allows. **Retention** keeps the two newest snapshots and every WAL segment that holds a record newer than the *older* kept snapshot. The older snapshot is the fallback: if the newest snapshot is corrupt (bit rot, a bad write), recovery loads the older one and replays WAL from there, which only works if that WAL was not deleted. With a single snapshot the fallback is "replay from LSN 1", so every segment stays. Deleting is the last step and a failure there only leaves extra files. Recovery cost is O(records since the snapshot).

## 8. Concurrency

**Implemented** (ADR 0009 started with one mutex; superseded by this). Two locks with a fixed order, `writer_mutex` then the state `shared_mutex`, never the reverse.

* Insert/Remove: take `writer_mutex` (one writer at a time); validate; append to the WAL and fsync **without** holding the shared lock (the slow part, so readers keep running during the fsync); then take the state lock exclusively only for the in-memory apply (metadata + index); release both; ack.
* Search: state lock shared; any number of concurrent readers.
* Checkpoint/Compact: `writer_mutex` only, so they never run alongside a WAL append or rotation and never write a snapshot whose `last_lsn` includes a record not yet applied in memory. Only the holder of `writer_mutex` changes the state, so it can read it next to searches. Compact takes the state lock just to swap in the rebuilt state (ADR 0016).
* **Writer-priority turnstile.** `std::shared_mutex` on glibc prefers readers: continuous searches starved inserts and checkpoints (a real hang in `ConcurrencyTest` on slow-fsync disks). An exclusive locker now holds a small `turnstile` mutex while it waits, and new readers pass through the turnstile first (`src/db/db.cc`).

Why not a lock-free or per-node-locked graph: the thesis of the project is filter strategy, not concurrent graph mutation, and a reader-writer lock is verifiable under ThreadSanitizer (tsan subset of the tests, run in CI). A single writer is a stated limitation (Section 10). Measured read-only scaling (SIFT100k, ef=100): 1 / 2 / 4 / 8 threads give 11.0k / 21.4k / 36.5k / 46.0k QPS.

## 9. Testing strategy

* **Differential tests.** Brute force is the oracle: HNSW at high `ef` must approach it; pre-filter must equal it exactly; at `s = 100%` all four strategies equal unfiltered search. SIFT100k recall is compared against hnswlib in an external script. A DB that reopens without a checkpoint must return the same ids, order and distances (Gate 1).
* **Format tests with golden bytes.** The WAL spec's worked example (header and delete record, with CRCs) is reproduced byte for byte; CRC32C is checked against its standard test vector; snapshot output is checked for determinism.
* **Reader-rule tests.** Each rule (short header, length-bit flip, valid CRC with bad content, torn record at EOF vs. followed by non-zero bytes, torn tail in an older segment, hidden higher-LSN record) has a case.
* **Fault injection.** `FaultInjectionEnv` models power loss: per file it tracks the synced length; on `SimulatePowerLoss()` it keeps the synced bytes plus a random contiguous prefix of the rest, and reverts creates and renames whose directory was never synced. It can fail a chosen `Sync()`. Tests assert the invariant: after reopening, every record acknowledged under `EveryRecord` is present, nothing unacknowledged appears out of order, and a poisoned DB recovers on reopen.
* **Recording Env.** Asserts the fsync ordering of WAL creation, checkpoint and retention call by call.
* **Crash harness** (`tools/crash_harness.cc`, `scripts/crash_loop.sh`). Runs the DB in a child process, `kill -9` at random points, reopens, checks the invariant. Result: 500 runs at dim 16 + 20 at dim 128, 114,131 acked ops, 37 kills inside a checkpoint, 0 lost, 0 phantom. The power-loss loop over `FaultInjectionEnv` (`tools/powerloss_loop.cc`): 1,000 runs x 2 sync policies, 0 violations (`docs/DURABILITY.md`). Real power loss, disk firmware that lies about flushes and network file systems are **not** tested.
* **Sanitizers.** ASan/UBSan across the unit tests; TSan on the concurrency, db, checkpoint and compaction tests (230 tests green on gcc and clang, debug / asan / release, plus the tsan subset in CI).

## 10. Limitations

* No neighbour repair: deleting a node leaves a tombstone in the graph; heavy deletion degrades connectivity until compaction.
* Compaction (`Compact()`) rebuilds the whole index; writes wait for it, and it needs memory for two.
* A single writer; readers run concurrently with it (Section 8).
* No quantization; everything is in memory at 4*D bytes per vector (no mmap, no disk-resident index such as DiskANN: it would complicate recovery and defeat the point, which is measuring filters).
* Filter attributes are integers, one value per vector; no free-text or float filters.
* The index construction is filter-unaware (no ACORN-style construction); traversal quality under restrictive filters is limited by the graph's connectivity, which is exactly what the percolation analysis quantifies.

## 11. Tooling note

The engine contains no third-party ANN code: HNSW, distance kernels, WAL and snapshots are written from scratch, with CRoaring as the only dependency (ADR 0004). hnswlib and FAISS-style libraries are used only as external reference points in benchmark scripts. Pretrained embedding models are allowed by the VectorForge rules and are used only to produce demo data.

## 12. Results

Measured on one laptop (i9-13900H, WSL2, GCC 13.3, AVX2, one pinned core); numbers and tables live in the README, not here, so they cannot drift:

* Headline chart and filtered-search table (SIFT1M, independent / correlated / anti-correlated): README "The chart" and "Results and findings"; full data in `results/final/2026-12-20/summary.md`.
* Percolation table (SIFT100k, d̄ = 19.75): README, produced by `graph_diag --components`.
* Planner v2 vs best fixed strategy: `results/day13/planner_v2.md`. Scaling 1k to 1M: `results/scaling/scaling.md`. M / efC sweep: `results/param_sweep/param_sweep.md`.
* Durability: `docs/DURABILITY.md`. Gates 0-3: `docs/GATES.md`.
