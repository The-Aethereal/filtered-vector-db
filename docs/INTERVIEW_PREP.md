# Interview prep (Day 19 mock interviews)

For both students, for campus placements. Use it as a question bank: cover the answers, say yours
out loud, then compare. Answers are short on purpose; in a real interview add one concrete number
or file name, then stop and let them ask.

**Numbers policy.** Say only numbers you have measured and can point to. Marked **[measured]**
below = backed by a file in the repo (README, `results/`, `docs/status/`, `docs/DURABILITY.md`); all
former **[fill]** placeholders have been replaced by final numbers. Genuinely open items (demo video, paper-search data) are not covered here. Check the README before you say a number. If you do not remember one, say "about"
and give the order of magnitude, never invent one.

Headline numbers (i9-13900H laptop, WSL2, GCC 13.3, AVX2, one pinned core; README and
`results/final/2026-12-20/summary.md`):
- SIFT100k, M=16, efC=200: recall@10 **0.9958 @ ef=100, equal to hnswlib**; mean level-0 degree
  d̄0 = **19.75** (below M0 = 32 because of the heuristic). SIFT1M: **0.981 @ ef=100**.
- Unfiltered graph vs brute force at recall ≥ 0.95: **77×** (SIFT100k), **175×** (SIFT1M).
- Planner (`auto`): within **0.75–0.98** of the best fixed strategy on SIFT1M, up to **152×** brute
  force; planner v1 had been up to 10.6× off.
- Percolation (SIFT100k): at s = 10 % the largest component holds 81 % of nodes, 52 % is reachable
  from the entry, strict recall 0.59. Correlated, 10 %: strict 5,860 QPS on SIFT1M = 44× pre-filter.
  Anti-correlated 10–50 %: everything degrades to scan speed.
- Durability: `kill -9` 500 runs @dim 16 + 20 @dim 128, 114,131 acked ops, 0 lost, 0 phantom;
  power loss 1,000 × 2 sync policies, 0 violations; Gates 0–3 PASS.
- Sync: EveryRecord 449 ins/s, EveryN(32) 8,184, None 15,069. Threads 1/2/4/8: 11.0k / 21.4k /
  36.5k / 46.0k QPS. SIMD kernels 9–10×, end to end build 20.9 → 13.9 s, QPS 7,354 → 9,612.
- v1.1 (`results/v1.1/README.md`): one paper question 8.8 s → 4.8 ms; slowest search during a compaction 12.6 s → 0.06 s;
  delete with 40,000 distinct values 0.43 → 0.002 ms; 30,000 simulated power losses and 400 `kill -9` runs, 0 violations.
- Snapshot SIFT1M (627 MiB) loads in 1.6 s, peak RSS 1.05× the file.
- Profile before SIMD: **`l2_sq_scalar` = 80.25 % of time** (90 % of instructions in callgrind);
  `search_layer` 18.3 %.

Contents: 1 HNSW and ANN · 2 Filtered search and percolation · 3 Roaring bitmaps · 4 WAL,
durability, fsync · 5 Snapshots and recovery · 6 Concurrency · 7 SIMD and profiling · 8 Testing and
fault injection · 9 C++ design · 10 Benchmarking · 11 What would you do differently · 12 System
design extensions · 13 Gotcha follow-ups · 14 Pitch scripts

---

## 1. HNSW and ANN

**Q1. What problem does the project solve, in one sentence?**
Approximate nearest-neighbour search over vectors where each vector also has attributes, and a query
can say "nearest 10 vectors *that satisfy this filter*", with the data surviving crashes. Pieces:
HNSW graph (`src/index/hnsw.cc`), Roaring-bitmap attribute index (`src/meta/`), WAL + snapshots
(`src/storage/`), four filter strategies (`src/query/strategies.cc`), all behind `VecDB`
(`include/vecdb/db.h`).

**Q2. Why HNSW rather than IVF, LSH or a tree?**
Graph search gives the best recall/QPS trade-off in memory at 128 to 960 dimensions, with
incremental inserts (no retraining like IVF centroids or PQ codebooks). Costs: memory (vectors +
links) and no clean delete. LSH needs many tables for high recall; k-d trees degrade at high dimension.

**Q3. Explain the HNSW structure and search.**
Multi-layer proximity graph. A node's top layer is random (geometric, mL = 1/ln M), so upper layers
are sparse "express lanes". Search enters at the top, does greedy descent (ef=1) to layer 1, then at
layer 0 runs best-first search with a candidate min-heap and a result max-heap of size `ef`; stop
when the best unexpanded candidate is worse than the worst result. Code: `HnswIndex::search_layer`.

**Q4. Build and query complexity?**
Query is roughly O(log n) hops times degree, in practice measured as distance computations (DCs);
it depends on `ef` far more than on n. Build is about O(n log n) DCs, each insert being a search
with `ef_construction` plus neighbour selection. These are empirical, not proven worst-case
bounds; say so.

**Q5. What do M, efConstruction and ef trade off?**
M: links per node (M0 = 2M at layer 0). Higher M gives better recall and robustness at low
selectivity, more memory and slower build. efC: build-time search width; higher gives a better
graph, slower build (we use 200). ef: query-time width; the recall/latency dial. Our default
M=16, M0=32, efC=200 (`HnswParams`).

**Q6. Why does the neighbour-selection heuristic help?**
Simple selection takes the M closest candidates, which cluster in one direction. The heuristic
(Alg. 4) keeps a candidate only if it is closer to the new node than to every already-selected
neighbour, giving links in diverse directions, so the graph connects clusters. Measured: simple
selection gave recall 0.9861 @ef=100 on SIFT100k; heuristic gave 0.9958, matching hnswlib
(`docs/status/A.md`). Side effect: mean level-0 degree is 19.75, not 32.

**Q7. How much memory per vector?**
SIFT: 128 floats = 512 B vectors, plus level-0 list (1 + 32) × 4 = 132 B, plus upper levels (about
1/M of nodes have a level above 0; 1 + 16 u32 each) and the level byte. So about 650 B/vector +
metadata. SIFT1M is about 0.65 GB; the laptop has 7.6 GB. (See the snapshot layout in
`docs/snapshot_format.md`: level 0 is `n × (count + M0 × u32)`.)

**Q8. Why derive levels from a hash instead of a running PRNG?**
Determinism under replay. `level(node) = floor(-ln u · mL)` with `u` from `splitmix64(seed ^ node)`
is stateless, so a live build, WAL replay and snapshot + WAL replay give each node the same level
regardless of order or restarts. A running PRNG would need its state persisted and would diverge if
any insert were skipped or reordered.

**Q9. How does `visited` work and why an epoch?**
`VisitedPool` (`src/index/visited_pool.h`) is a `uint32` array stamped with the current epoch;
"clear" is `++epoch` (O(1)), with a full clear only on wraparound. A `vector<bool>` or hash set
would cost O(n) clearing or hashing per query.

**Q10. Recall 0.981 on SIFT1M vs 0.9958 on SIFT100k: why lower?**
Same ef over 10× more points means harder search (more candidates compete per hop, longer paths).
Recall at fixed ef falls with n; you buy it back with higher ef, which costs DCs. Always compare at
equal recall, not equal ef. (An early 0.952 for SIFT1M in an old log was a stale simple-selection
binary; the correct, reproduced value is 0.981.)

---

## 2. Filtered search and percolation

**Q11. What are the four strategies?**
`Strategy` enum in `include/vecdb/db.h`, implemented in `src/query/strategies.cc`:
**Pre** (evaluate the filter to a bitmap, brute-force scan the passing set; exact), **Post** (search
unfiltered with a widened ef' = min(2048, max(ef, α·k/s)), α=2, then drop failures), **Traverse-Strict**
(only visit neighbours that pass; no DC spent on failing nodes), **Traverse-Permissive** (visit and
expand everything, only collect passing nodes, with a DC budget, default 2·|S|). Auto (planner)
chooses among them.

**Q12. When does pre-filtering win, and why?**
At low selectivity (small |S|). Cost is |S| DCs, exact, with no recall loss, and it does not depend
on graph quality. Once |S| is below roughly what graph search would spend (hundreds to few thousand
DCs), scanning S is both cheaper and perfect. Tests: Pre = brute-force at 0.1 to 50 % selectivity.

**Q13. Why does strict traversal fail at low selectivity? What is percolation here?**
Strict walks only on the subgraph induced by passing nodes. Each node keeps ~d̄ neighbours, of
which ~s·d̄ pass. When s·d̄ drops below about 1, the induced graph shatters into small components
(a random graph's percolation threshold: no giant component), so the search starts in an "island"
and cannot reach the true neighbours. Knee ≈ s ≈ 1/d̄; with d̄0 = 19.75 that predicts around
5 %. An order-of-magnitude guide, not a law: HNSW graphs are not random graphs (clustered,
heuristic-pruned, directed). Measured on SIFT100k with `graph_diag --components` (independent filter, d̄ = 19.75): s = 1 %
gives 894 components and 0.5 % in the largest; s = 10 % (d̄·s ≈ 2) has one giant component
holding 81 %, 52 % reachable from the entry, strict recall 0.59; s = 50 % has 99.95 % in the giant
component and strict recall 0.96. So the knee is where predicted, near s ≈ 5 %. Correlated filters
stay connected far below it (passing degree 4.6–12.7), which is why strict is the right choice
there.

**Q14. What do you do when strict returns fewer than k results?**
`search_filtered` falls back to Pre if the result has fewer than min(k, |S|) items and sets
`SearchStats::fallback`. This guarantees a full answer and makes the fallback rate a measurable
signal of percolation.

**Q15. What stops permissive traversal from scanning the whole graph?**
A DC budget (`max_dist_comps`, default 2·|S|) checked in the search loop; on hit it stops and sets
`budget_hit`. Expected cost is ~1/s visited nodes per useful one, so the budget caps the damage, and
the Pre fallback covers the case where it returns too few results.

**Q16. Why is permissive often best in the 5 to 100 % range?**
It never loses connectivity (it passes through failing nodes as stepping stones), so recall stays
high; the price is wasted DCs ~1/s. Strict is cheaper but breaks near the knee; Post is cheapest at
high s but needs ef' ~ k/s, which blows up as s falls.

**Q17. How does ACORN fix this, and did you do it?**
ACORN builds a denser graph (larger M, expanded neighbourhoods, 2-hop expansion) so the
passing-induced subgraph stays connected at lower s. We did not implement it (it is in the README's next
steps); we chose strategy selection per query with a planner instead. Planner v2 uses exact |S|, the
mean degree d̄ and a zero-distance-computation probe of the query's neighbourhood; it is within
0.75–0.98 of the best fixed strategy on SIFT1M. Planner v1 used global selectivity only and was up
to 10.6× off on correlated and anti-correlated filters: the probe fixed that.

**Q18. How would the planner estimate selectivity without exact bitmaps?**
Exact bitmaps are cheap here (Roaring cardinality of AND/OR is fast), which is why we use exact
|S|. But exact global |S| is not enough: correlation between filter and query decides whether the
neighbourhood passes, hence the local probe in planner v2. Without bitmaps: histograms per attribute or
sampling. Both fail under correlated attributes (independence assumption multiplies marginals);
fix by sampling the joint or exact bitmap ops. Avoid overfitting the cost model by fitting
thresholds on one dataset: validate on a held-out dataset/filters.

**Q19. How do deletes interact with filtering?**
Deletes are tombstones: pass = filter AND NOT tombstones. Deleted nodes stay in the graph as stepping
stones. Lots of deletes damage connectivity the same way a low-selectivity filter does, so
`Compact()` rebuilds the index without tombstones; searches go on meanwhile, writes wait (Q45).

---

## 3. Roaring bitmaps

**Q20. Why Roaring instead of `std::vector<bool>`, sorted vectors or hash sets?**
Compressed, fast set algebra (AND/OR/ANDNOT, cardinality) over dense and sparse sets. Per-value
inverted index: attribute value to bitmap of NodeIds (`MetadataStore`, `src/meta/`). A filter
AST (`src/meta/filter.h`, `filter_eval.cc`) evaluates to one bitmap by combining those.

**Q21. How does Roaring work internally?**
Space is split by the high 16 bits into containers keyed in a sorted array; each holds the low 16
bits as an array container (≤ 4096 values, sorted `uint16`), a bitmap container (8 KiB, 1024 words)
or a run container (run-length). It picks the smallest per container. Set operations are
container-by-container with SIMD-friendly kernels.

**Q22. Why NodeId (dense u32) instead of VecId (u64)?**
Roaring is 32-bit; dense internal ids make bitmaps compact and double as array indices for
vectors/links. The id map translates user `VecId` ↔ `NodeId`.

**Q23. How are bitmaps persisted?**
Snapshot section 202: per attribute, per value (ascending) `value u32, nbytes u32, Roaring portable
bytes` (`docs/snapshot_format.md`). The portable format is the cross-language, endian-defined one,
and iterating in key order makes output deterministic.

**Q24. How do you use the bitmap inside the traversal?**
`Pred` is a template on `HnswIndex::search`; strict/permissive call `passing.contains(node)`.
Template so the predicate inlines and there is no `std::function` call per node. Lesson from
measurement: building the per-query bitset element by element was O(|S|), up to 4 ms/query at
s = 100 % on SIFT1M, more than the search; bulk `roaring_bitmap_to_bitset` made graph strategies up
to 25× faster, and Post needs no bitset at all.

**Q25. How do range filters (price < 100) work?**
Two ways to the same exact set (`MetadataStore::eval_range`). Few distinct values in the range: union their bitmaps.
Many (a price, a timestamp): one branch-free pass over the column. The switch is at about one value per 256 rows, because finding
and merging one tiny bitmap costs about as much as comparing 256 numbers **[measured: results/v1.1]**. Attention: a
missing attribute reads as 0 in the column, so value 0 always comes from its bitmap. For much larger data: a sorted column or a
bit-sliced index.

---

## 4. WAL, durability and fsync

**Q26. What is the write path?**
`VecDB::Insert`: lock the writer mutex, validate, append record to the WAL, `fsync`
(policy `SyncPolicy::EveryRecord`), only then apply to the index and metadata, then ack. Order is
WAL, then apply, then ack (`src/db/db.cc`).

**Q27. Why is the ack after the fsync?**
The ack is a promise. If we ack before the data is on stable storage, a crash can lose an
acknowledged write. After fsync the record is durable; replay re-applies it.

**Q28. What does fsync guarantee, and what does it not?**
It asks the OS to flush the file's dirty pages to the device and (on a sane stack) the device cache;
on success the bytes survive power loss. It does not make file *creation/rename* durable; that is the
directory entry, so you must `fsync` the directory too. It also depends on hardware not lying
(consumer SSD write caches, virtualised disks such as WSL).

**Q29. Why fsync the directory?**
A new segment file or a renamed snapshot is a directory-entry change. Without `SyncDir`, after a
crash the file's data may be durable but the file may not be reachable. We do: write header, Sync,
SyncDir, then ack records in that segment; snapshot: `snap.tmp`, Sync, Rename, SyncDir.

**Q30. What happens when fsync fails?**
We never retry. After a failed fsync the kernel may have dropped the dirty pages and marked them
clean, so a retry can "succeed" without the data being durable (the PostgreSQL fsyncgate lesson).
The DB is poisoned: every later call returns the error until reopen, and recovery rebuilds from
what is verifiably on disk.

**Q31. How do you tell a torn write from a corrupted length field?**
Reader rule (`docs/wal_format.md` §5): a torn tail is only the last thing in a segment (record
reaches EOF or only zeros follow). A bad CRC with non-zero bytes after it, an oversized
`payload_len` with plenty of file after, or a CRC-valid record that is semantically invalid
(bad type, unsorted attrs, wrong LSN) is **corruption**: refuse to open and report the offset. We never skip a record in the middle.
Extra check: before accepting a torn tail, scan the tail for any CRC-valid record with a higher LSN;
if there is one it is corruption, not a tear.

**Q32. Why CRC32C and not SHA-256?**
Goal is detecting accidental corruption/torn writes, not adversaries. CRC32C is fast (hardware
instruction on x86/ARM) and has strong burst-error guarantees. A cryptographic hash costs more
and adds nothing against accidents. Not for tamper resistance; say that.

**Q33. Why is the LSN continuous across segments, and never reused?**
It lets the reader check `lsn == previous + 1` to detect lost or duplicated records, and a snapshot
records `last_lsn` so replay starts at `last_lsn + 1`. Never reusing LSNs after a torn-tail
truncate keeps the identity of a record stable.

**Q34. What does `kill -9` test that power loss does not, and vice versa?**
`kill -9` loses the process but not the OS page cache, so it tests the replay/logic and torn
*process-level* writes, but everything written (even unsynced) survives. Power loss drops unsynced
data and un-synced directory ops; that is what `FaultInjectionEnv` simulates in-process
(synced prefix + random prefix of unsynced bytes). You need both: real kill for the real syscalls,
simulation for the data-loss cases a laptop cannot trigger.

**Q35. What does a batch insert change, and is it atomic?**
`InsertBatch` writes one ordinary log record per item and fsyncs once, so the fsync is shared: 136-161 inserts/s one by one,
2,200-3,300 in batches of 32, 4,200 in batches of 256 **[measured]**. After that the graph insert dominates. It is not atomic: a
crash in the middle leaves the first items in order, never a hole, because the log is replayed until its torn end. Atomicity would
need a commit record and a format change; repeating the batch is safe, because existing ids are reported. Group commit *across*
callers is the next step and only pays with many writers.

---

## 5. Snapshots and recovery

**Q36. Why WAL + snapshot instead of updating in place?**
Appending is sequential and atomic-ish; in-place updates of a graph risk half-written pages and
need complex recovery. WAL gives durability of each op cheaply; snapshots bound recovery time and
let us delete old WAL.

**Q37. What is in a snapshot, and how do you make it safe?**
`snap-<last_lsn>.bin`: header, section table (id, crc, offset, size), table CRC, then sections
(HNSW arrays, vectors, metadata, bitmaps). Each section has its own CRC32C. Written to `snap.tmp`,
Sync, Rename, SyncDir, so it either exists complete or not at all.

**Q38. What if you crash mid-snapshot?**
The temp file is ignored (never renamed), WAL is untouched (we only delete WAL *after* the new
snapshot is durable, `Checkpoint` step 4), so recovery uses the previous snapshot + WAL.

**Q39. What if the newest snapshot is corrupt?**
Recovery loads the newest *valid* snapshot, falling back to the older retained one, and
replays WAL from that LSN. A snapshot that fails to load is renamed `*.bad` so retention does not
count it. We keep two snapshots plus the WAL needed by the older one for exactly this.

**Q40. How is recovery deterministic?**
Level assignment is a pure function of (seed, node id); snapshots write arrays as in memory with
unused slots zeroed and maps iterated in key order, so the same input gives identical bytes; replay
applies records in LSN order. The Gate 1 test checks a reopened DB returns identical ids, order and
distances to the original.

**Q41. How long does recovery take, and how would you speed it up?**
Snapshot load is mostly sequential read; WAL replay re-inserts into HNSW, which is the expensive part
(build cost per record): 7.9 s for 40,000 vectors against 0.10 s from a snapshot **[measured]**. So a checkpoint starts by
itself after 10,000 writes and a quarter of the vector count: the log stays short, and the total work of rewriting
snapshots stays proportional to the writes. Another option is to store graph edges in the WAL.
Measured: the SIFT1M snapshot (627 MiB) loads in 1.6 s with peak RSS 1.05× the file; replaying 100k
inserts took 16.2 s in the Gate 3 run (34.6 s in the first Gate 1 run, before SIMD).

---

## 6. Concurrency

**Q42. What is the locking design?**
A `writer_mutex` (one writer at a time) is taken first, then a `shared_mutex` (`state_mutex`) that
searches take shared and the apply step takes exclusive (`src/db/db.cc`). The WAL append + fsync
happens without the shared lock, so readers run during the slow part. Fixed lock order
writer_mutex then state lock avoids deadlock. glibc's `shared_mutex` prefers readers, so continuous
searches starved inserts and checkpoints; we added a writer-priority turnstile (a mutex that waiting
writers hold and new readers pass through first). Read-only scaling at ef=100: 1/2/4/8 threads
11.0k / 21.4k / 36.5k / 46.0k QPS (4.2× at 8 on the i9's mixed P/E cores).

**Q43. Why must Checkpoint take the writer mutex first?**
So no write is logged-but-unapplied (or applied-but-unlogged) while the snapshot is read:
the snapshot's `last_lsn` must match exactly the state it contains. And because only the holder of
`writer_mutex` may change the state, it can read all of it without the state lock, next to searches.

**Q44. What breaks with concurrent writers?**
HNSW insert mutates neighbour lists of many nodes (back-links, shrink), the WAL needs a total order
(LSN order must equal apply order, or replay diverges), and ids must be unique. So: one writer,
many readers. Scaling writes would need per-node locks (like hnswlib) and a defined order.

**Q45. How do searches run during a checkpoint or a compaction?**
Both hold only `writer_mutex` (ADR 0016). All in-memory state is one struct. A checkpoint just reads it. A compaction
builds a second struct from the live vectors, writes *its* snapshot, and only then takes the state lock to swap two pointers. The
snapshot is the commit point: if writing it fails, nothing in memory has changed. Before: a search waited 12.6 s for a compaction of
40,000 vectors; now at most 0.06 s, with 165,000 searches finished meanwhile **[measured]**. Price: writes wait, and memory for two indexes.
*Follow-up: why not let writes continue?* The rebuild would need a second log of changes to replay into the new index.

**Q45b. How is that tested without depending on timing?**
A fake file system holds the snapshot's fsync until 100 searches have returned (`MaintenanceTest`). If the lock were held, the test would
hang, not flake.

**Q46. How did you test it?**
TSan preset (`CMakePresets.json`) on `ConcurrencyTest` (readers while a writer inserts, removes and
checkpoints) plus the db, checkpoint and compaction tests: the tsan subset passed 25/25 and no data
race was reported (do not claim TSan found one). The concurrency bug we did find was reader
starvation of writers (a test hang on a slow-fsync disk), fixed with the turnstile and by pacing the
checkpointer in the test.

---

## 7. SIMD and profiling

**Q47. What did the profile show, and what did you do?**
perf on SIFT100k (build + 1000 searches): `l2_sq_scalar` 80.25 % of time, `search_layer` 18.3 %
(`docs/profiling/day06.md`). Callgrind: 90 % of instructions in the scalar distance. So distances
were the lever: AVX2/FMA kernels (`src/distance/`), runtime dispatch (`detect_simd`; NEON on aarch64;
`VECDB_SIMD=scalar` forces scalar). Amdahl: if 80 % is sped up by 10×, the whole is bounded at
~1/(0.2 + 0.08) ≈ 3.6×. Measured: kernels 9–10× the scalar kernel, but end to end build
20.9 → 13.9 s (1.5×) and QPS @ ef=100 7,354 → 9,612 (1.3×) with identical recall: after SIMD,
search is memory-bound (random neighbour-list and vector loads).

**Q48. Why doesn't the compiler vectorise the scalar loop?**
Floating-point addition is not associative; without `-ffast-math` the compiler must keep the
sequential order of the sum reduction, so it can't reorder into SIMD lanes. Hand-written code
uses several independent accumulators.

**Q49. Why 4 accumulators?**
FMA latency (~4 cycles) × throughput (2/cycle) means ~8 independent chains hide latency; with one
accumulator you are latency-bound. 4 vectors × 8 floats = 32 floats per loop, covering SIFT's 128
dims in 4 iterations. The count is 4 in `src/distance/avx2.cc`; we did not sweep other counts, so say it was chosen from
the latency argument, not tuned.

**Q50. Why does SIMD help more on GIST (960-d) than SIFT (128-d)?**
Longer vectors amortise the loop and horizontal-reduction overhead, and the work is more
compute-bound; at 128-d memory latency of random neighbour loads is a larger fraction (so prefetching
matters). Measured kernel speedup: L2 9.0× at d=128 and 10.3× at d=960 (`docs/profiling/day10.md`, noisy
shared box). We did not measure end-to-end GIST100k, so do not quote one.

**Q51. What is IPC telling you, and what could you not measure?**
Distances are 80 % of time but 90 % of instructions; `search_layer` is 18 % of time but ~5 % of
instructions, so it has much lower IPC, i.e. it waits on memory (random neighbour lists and
vectors). WSL2 exposes no hardware counters, so `perf stat` IPC and cache misses are not available
there; we said so and left it for native Linux.

**Q52. Does FMA change results?**
FMA rounds once, so sums differ in the last bits and near ties can reorder. So tests compare
recall and top-10 overlap, not bit-identical ids.

---

## 8. Testing strategy and fault injection

**Q53. How do you test durability?**
Three layers: (1) unit tests of WAL writer/reader (reader-rule cases: torn tail, flipped length bit,
valid-CRC garbage); (2) `FaultInjectionEnv` (`src/storage/fault_env.h`): tracks synced vs unsynced
length per file and unsynced directory ops, `SimulatePowerLoss(seed)` keeps a random prefix of
unsynced bytes, `FailSyncAfter(n)`/`FailAppendAfter(n)` inject errors; (3) real `kill -9` runs
(`tools/crash_harness.cc`: 500 runs at dim 16 + 20 at dim 128, 114,131 acked ops, 37 kills inside a
checkpoint, 0 lost, 0 phantom; plus 1,000 × 2 sync policies of simulated power loss, 0 violations). Invariant: every acknowledged write is present after
recovery, and nothing partial is.

**Q54. What is `RecordingEnv` for?**
It records the sequence of file operations so tests can assert ordering (e.g. Sync before ack,
SyncDir after rename). The ordering rule is the thing most likely to be wrong and hardest to see.

**Q55. How do you test the index?**
Against `BruteForce` (exact) for recall; s = 100 % must equal unfiltered top-10; Pre equals brute
force at all selectivities; strict never returns a failing node; the graph is compared with hnswlib
on recall (`tools/hnswlib_ref.py`) as an external reference only, never in the engine.

**Q56. What bugs did testing and measurement find?**
(1) Poison was triggered by a rejected record as well as I/O failure; fixed to poison only on WAL
I/O failure. (2) Permissive search that hit its budget returned k poor results; "budget hit means
fall back to Pre" took Gate 2 recall at s = 1 % from 0.77 to 1.00. (3) A code review found that
truncating a torn WAL tail was never fsynced, so a second crash could resurrect the torn bytes; the
fault-injection filesystem now models truncate durability. (4) `shared_mutex` reader starvation
(see Q42). (5) The O(|S|) per-query bitset (Q24) and planner v1's global-selectivity choice (Q17),
both found by benchmarks, not tests.

---

## 9. C++ design choices

**Q57. Why `Status` / `Result<T>` instead of exceptions?**
Errors like I/O failure and corruption are expected; they should be visible in signatures and
checked. Exceptions in the middle of a mutating index operation leave half-updated state.
`Result<T>` is `std::variant<T, Status>` (GCC 11: no `std::expected`).

**Q58. Why pimpl for `VecDB`?**
Stable public header (`include/vecdb/db.h`), hides locks and internals, compile times.

**Q59. Why an `Env` abstraction?**
Dependency injection for I/O: `PosixEnv` in production, `FaultInjectionEnv` and `RecordingEnv` in
tests (same idea as RocksDB's Env). Without it, power-loss and fsync-failure testing is impossible
in-process.

**Q60. Why write integers field by field, little-endian?**
No struct `memcpy`: avoids padding and endianness dependence, so formats are defined by the spec
(`docs/wal_format.md`), not the compiler. Snapshot arrays are bulk-copied under a `static_assert`
on little-endian.

**Q61. Why a template predicate rather than `std::function`?**
Inlining in the hot loop; no indirection per visited node.

---

## 10. Benchmarking methodology

**Q62. How did you make the comparison fair?**
Same data, same machine, same recall target, single thread, warm-up, same distance kernel; compare
at **equal recall** (QPS vs recall curve over ef), not at equal ef. hnswlib is the external
reference for the graph only.

**Q63. Why report distance computations (DCs)?**
Hardware-independent cost, immune to noisy shared machines; wall-clock QPS depends on CPU, SIMD,
cache. Report both, trust DCs for algorithm comparison.

**Q64. How did you handle noisy hardware?**
Warm-up, 3 repetitions, median with spread flagged above 5 %, pinned to core 2, no other jobs, record the
environment (`docs/env/B-laptop.md`: i9-13900H, WSL2, 7.6 GB). Be upfront: WSL2 is a noisy
platform.

**Q65. What are the limits of your evaluation?**
SIFT is easy and its attributes are synthetic (we generate attributes with chosen selectivity,
usually independent of vector position); real data has correlation between filter and
vector, which hurts filtered search more. Mention it before they do.

---

## 11. What would you do differently

**Q66. Name three things.**
(1) A faster recovery path: WAL replay rebuilds the graph. (2) Writes during a compaction, and more than one writer. (3) Filter-aware graph construction (ACORN) or
filter-partitioned sub-indexes for anti-correlated workloads, which are scan-bound with one graph.
Also: real (non-synthetic) attributes, quantisation (SQ8/PQ), a disk-resident index.

**Q67. What was the most expensive mistake?**
Have your own honest one. A good template: "We assumed X, measured Y, changed Z." Examples from the
repo: simple neighbour selection gave 0.9861 recall, the heuristic 0.9958; or: we assumed global
selectivity was enough for the planner, measured it up to 10.6× off, and added the local probe. Or, the best one:
we spent days on microseconds in the search while every question took 8.8 s, because the program around it started from zero each
time (Q72).
The "0.952 on SIFT1M" scare was a stale binary: record the commit with every number.

---

## 12. System-design extensions

**Q68. How would you go to 1B vectors?**
Shard by id (hash) or by cluster; each shard runs a VecDB; a router fans out the query, each shard
returns top-k, the router merges (k-way merge by distance). Memory: quantisation (PQ/SQ), or
disk-resident graphs (DiskANN/Vamana: graph on SSD, compressed vectors in RAM). Filters are applied
per shard (bitmaps stay local).

**Q69. Replication?**
WAL shipping: the LSN-ordered log is already the replication log. Leader appends, followers apply
in order; a quorum ack before the client ack gives durability against node loss. Reads from
followers are stale by replication lag. Leader election via Raft/etcd (do not build your own).

**Q70. Where does a GPU fit?**
Batch distance computation and brute-force/IVF-style search benefit; the pointer-chasing HNSW is a
poor GPU fit (CAGRA is a GPU-native graph). Not worth it at single-node CPU scale.

**Q71. What changes for disk-resident data?**
Random reads dominate: put the top layers/entry points and compressed vectors in RAM, fetch full
vectors for re-ranking, align nodes to pages, issue reads in parallel. The WAL/snapshot design would
need page-based checkpointing rather than whole-graph snapshots.

---

## 12b. Questions about v1.1

**Q72. Where was the 10x?**
Not in the search. One paper question took 8.8 s; the vector search was 0.4 ms of it. The rest was starting PyTorch, loading the
model and opening the database, for every question. A server that does this once answers in 4.8 ms, 1,842 times as fast **[measured]**.
Lesson: profile what the user waits for, not the part you find interesting.

**Q73. Why did the planner lose recall, and how do you know it is fixed?**
It was tuned on SIFT only. On overlapping clusters it chose strict traversal although matches were no denser near the query
than elsewhere; the filtered graph fell into islands and recall dropped to 0.60 while an exact scan cost the same. Now strict needs
twice the global density (ADR 0018). Tuned on one set of queries, judged on another: 4 bad filters of 38 became 0, and SIFT results are identical.
The first held-out check failed: 2 of 60 queries still went wrong. That is what held-out data is for.

**Q74. Why does the database store its settings, and why keep a special case for old cosine databases?**
Every tool had its own idea of them, and a wrong one gave wrong scores or another graph without an error (ADR 0015). The old command
line tool stored normalised vectors as inner product. Converting them would change stored data and results; one flag keeps both
bit-identical.

**Q75. The site: why one process, and what if 1,000 people come from one address?**
The engine allows one process per directory. Searches release Python's lock and run on 8 threads. The first load test refused
students behind one campus address, because the limit was per address: now it is far above what 1,000 people need, and a bounded queue
protects the server instead. No login, no cookies; return visits are counted as one word a day without an identifier.

**Q76. How does the site find exact names if it searches by meaning?**
It merges two rankings with reciprocal rank fusion: nearest vectors, and papers that contain every typed word. arXiv numbers went from 0 % to
100 % found, and a name plus one more word of a title from 33 % to 92 %. A plain question rarely has all its words in one paper, so it is
not affected.

**Q77. You deleted tests. How do you know the suite still protects you?**
Coverage of `src/` is the same (96.31 %), but coverage only says that a line ran. So a script breaks 25 important lines one at a time, for
example the fsync before an acknowledgement, and each time a test must fail. The first run found a gap that the old suite had too: strict
traversal could measure nodes that fail the filter. The answers stay right, only the speed is lost, so no test had noticed. Most of the time saved
came from putting temporary databases in memory: four tests had waited 543 of 657 s for fsync, and what a real disk does is tested elsewhere.

---

## 13. Ten gotcha follow-ups

1. **"Your DB acked the write. Is it on disk?"** Only if `SyncPolicy::EveryRecord` (the default);
   with a looser policy the ack can precede fsync and the guarantee shrinks to "survives process
   crash". State the policy.
2. **"fsync returned success; are you sure?"** Hardware or virtualisation may lie, and on WSL2/VM
   disks we cannot verify. We tested logic with simulated power loss, not real power cuts.
3. **"Recall 0.9958: recall of what?"** recall@10 vs exact brute-force ground truth, SIFT100k
   (100k base vectors), ef=100, M=16, efC=200, the 1,000-query set; not SIFT1M (0.981) and not filtered.
4. **"Your knee prediction is 1/d̄: is it proven?"** No. It is the random-graph percolation heuristic.
   Measured on SIFT100k it landed where predicted (s = 10 %, d̄·s ≈ 2: giant component 81 %, strict
   recall 0.59; s = 1 %: 894 components), but correlated filters break far later, so it is a guide.
5. **"Why not just always Pre-filter?"** Cost is |S| DCs: at 50 % of 1M that is 500k DCs per query,
   far more than a graph search. Pre only wins at small |S|.
6. **"Delete is a tombstone: isn't that a leak?"** Yes; space and connectivity degrade until
   `Compact()`. Deleted nodes still cost DCs as stepping stones.
7. **"Two threads call Checkpoint and Insert."** Checkpoint takes the writer mutex first, so they are
   serialised; the snapshot's `last_lsn` matches its state exactly.
8. **"You compared to hnswlib: why not use it?"** Learning goal and control over WAL/filter
   integration; hnswlib is a reference for correctness of recall only.
9. **"A torn tail vs a flipped bit in the middle?"** Torn only at the end (EOF/zeros); anything else
   with CRC error and non-zero bytes after it is corruption: refuse to open, never skip.
10. **"Why is SIMD only ~1.3-1.5x end-to-end if the kernel is 9-10x?"** Amdahl: distances were 80 % of
    time before; after speeding them up the rest (heaps, cache misses, visited checks) dominates
    (build 20.9 → 13.9 s, QPS 7,354 → 9,612). Neighbour-list prefetch is already in; next lever is a
    leaner `search_layer`.

---

## 14. Pitch scripts

### 2-minute pitch (about 280 words)
"We built a filtered vector database in C++20 as a team of two. The problem: vector search finds
the nearest neighbours, but real queries say 'nearest 10 that are in stock and under this price'.
The hard part is the combination of approximate search and filters, plus not losing data.

The engine has three parts. First, an HNSW graph index we wrote from scratch; on SIFT100k it
reaches recall 0.9958 at ef=100, the same as hnswlib. Second, a filter index: Roaring bitmaps per
attribute value, evaluated into a single set of allowed rows. Third, durability: every write goes
to a write-ahead log and is fsynced before we acknowledge it; checkpoints write checksummed
snapshots, and recovery picks the newest valid one and replays the log.

Our main finding is about filtering. If you only walk through passing nodes, the graph falls
apart once the filter is selective enough, a percolation effect that starts around selectivity
1/d̄, where d̄ is the average degree, about 20 here. So we implemented four strategies, pre-filter,
post-filter, strict and permissive traversal, and pick between them by selectivity, always
falling back to an exact scan if a strategy returns too few results.

On engineering: profiling showed 80 % of time in the scalar distance function, so we wrote AVX2
kernels with runtime dispatch. For durability we built a fault-injection file layer that simulates
power loss and failed fsyncs, and tested crash recovery with it and with real kill -9.

What I'd do next: updates without re-sending the vector, quantisation, and sharding."
(All numbers are from the final README; re-check before saying them.)

### 5-minute pitch (structure with timings)
1. **Hook and problem (30 s).** Filtered ANN; why it matters (RAG, e-commerce); why naive
   post-filtering fails.
2. **Architecture (45 s).** Seven modules: core, distance, index, meta, storage, query, db; writes go
   "right then down" (log, then memory), reads through the planner; the index never does file I/O.
   Draw it on the whiteboard.
3. **Index (45 s).** HNSW from scratch; heuristic selection (0.9861 to 0.9958 recall, = hnswlib);
   deterministic hash-derived levels so replay is reproducible.
4. **Filtering (75 s).** Four strategies; percolation story: d̄0 = 19.75, knee near 1/d̄ (measured
   knee: s = 10 %, d̄·s ≈ 2, giant component 81 %, strict recall 0.59); permissive with a budget; Pre as exact fallback; tombstones as one more filter.
5. **Durability (60 s).** WAL format (CRC32C, LSN, torn tail vs corruption rule); fsync then ack;
   SyncDir; poison on fsync failure, never retry; snapshots tmp, sync, rename, sync dir; fallback to
   older snapshot.
6. **Performance and testing (45 s).** perf: 80 % in L2; AVX2 kernels 9-10× (end to end 1.3-1.5×); Amdahl
   caveat; FaultInjectionEnv; kill -9 (500 + 20 runs, 0 lost); sanitizers; equal-recall
   benchmarking; planner within 0.75-0.98 of best, up to 152× brute.
7. **Limits and next steps (20 s).** Single writer, whole-graph snapshots, numeric attributes only,
   one value per attribute; next: quantisation, sharding/WAL-shipping replication.
8. **Close (10 s).** Offer to dive into any part: "happy to go deep on the WAL reader rule or the
   percolation analysis".

Split for two people: A (index and query) takes sections 3, 4 and 6 (index half); B (storage and
performance) takes sections 5 and 6 (perf and kernels). Both do 1, 2 and 7.
