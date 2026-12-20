# Day 13

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 13 · A — Anti-correlated regime, SIFT1M dev sweep, parameter sweep

**Learn.** Nothing new to read. Today is about collecting data you can trust.
The anti-correlated regime. The filter picks vectors in clusters far from the query. It is the
hardest case for every strategy except pre-filter.
Distance computations (DCs) count how many vector comparisons a search made. Unlike
time, they don’t change on a noisy shared machine, so they are your backup evidence and
later feed the planner.
Filter time separately. Measure how long evaluating the filter takes on its own, because a
50% cluster filter merges about 500 bitmaps per query.
Parameter trade-off (VectorForge). The brief asks for plots of accuracy vs speed vs
memory as algorithm parameters change. A small M/efC sweep on SIFT100k shows it; run
the 1M part as an overnight job.

**Build.** Anti-correlated regime; DC counters through all strategies; SIFT1M development
sweep (1,000 queries) in all 3 regimes with ef ∈ {16, 32, …, 512}; end-to-end time with the
filter share recorded separately; per-query |S| saved; SIFT100k parameter sweep M ∈ {8,
16, 32} × efC ∈ {100, 200, 400}.

**Tasks.**
Add the anti-correlated regime (farthest clusters)
DC counters through all four strategies
SIFT1M development sweep: 1,000 queries, all 3 regimes, ef ∈ {16, 32, …, 512}; end-toend time with the filter share recorded separately; save |S| for every query
One plot per regime, side by side; histogram of per-query selectivity for the cluster
regimes



SIFT100k parameter-trade-off sweep: M ∈ {8, 16, 32}, efC ∈ {100, 200, 400}, ef swept;
plot recall vs QPS, and memory and build time vs M; save the full configuration in the
results JSON

**Done when.** Results JSON for 3 regimes × 5 s × 4 strategies; side-by-side plot per regime;
histogram of per-query selectivity for the cluster regimes; SIFT100k M/efC trade-off plots
committed.

## Day 13 · B — Reader/writer concurrency and TSan

**Learn.** From one thing at a time to many. Now many searches run in parallel while one
writer inserts.
shared_mutex is a lock with two modes. Many readers can hold it shared at the same

time; a writer takes it exclusive and waits until it is alone. Never take the shared lock and
then try to upgrade it to exclusive: there is no safe way, and a writer can slip in between.
A data race is two threads touching the same memory, at least one of them writing, with
no lock. The result is undefined. Watch for hidden shared state inside a “read-only”
search: stats counters, the visited array, a cached bitset. Give each thread its own.
ThreadSanitizer (TSan, -fsanitize=thread ) watches every memory access and reports
races with both threads’ stack traces.
Don’t hold the exclusive lock during an fsync. Use a separate writer_mutex for the whole
Insert/Remove (duplicate check, WAL append, Sync), and take shared_mutex exclusively
only for the short apply step. Only one writer runs at a time, so log order still equals apply
order, and readers no longer stall for a disk flush on every insert. Checkpoint and
Compact also take writer_mutex first, then shared_mutex exclusively, so they never run
alongside a WAL write and never snapshot a record that isn’t applied yet. The lock order is
always writer_mutex → shared_mutex , never the reverse; a fixed order is what rules out
deadlock.
False sharing. Two threads updating counters that sit next to each other slow each other
down even without a race. Pad per-thread counters to 64 bytes. Read: Williams, C++
Concurrency in Action, ch. 3–4; Clang ThreadSanitizer docs.

**Build.** Writer/reader locking in VecDB with the fixed lock order writer_mutex →
shared_mutex : Search takes shared_mutex shared; Insert/Remove hold writer_mutex
across WAL + Sync and take shared_mutex exclusively only to apply; Checkpoint and
Compact take writer_mutex first, then shared_mutex exclusively. Visited pool per index
and thread, size-checked each search; tsan preset stress test.

**Tasks.**



One writer_mutex and one std::shared_mutex in VecDB; enforce the lock order
writer_mutex → shared_mutex everywhere
Search takes shared_mutex shared
Insert / Remove: writer_mutex → dup check (or NotFound) → WAL append → Sync →
shared_mutex exclusive only for apply
Checkpoint / Compact: writer_mutex → shared_mutex exclusive for the whole
operation
Visited pool per index and thread, size-checked at the start of each search
Pad per-thread counters to 64 bytes
tsan preset stress test: 1 writer + 8 readers, 60 s, 50k vectors → TSan clean
Add an assert that readers never see a node whose WAL record isn’t written
TSan test: Checkpoint runs concurrently with inserts; after recovery, zero lost acked
records

**Done when.** TSan clean: 1 writer + 8 readers, 60 s, 50k vectors; an assert proves readers
never see a node whose WAL record isn’t written; with EveryRecord inserts running,
reader p99 latency stays below one fsync time; Checkpoint concurrent with inserts under
TSan loses zero acked records after recovery.
