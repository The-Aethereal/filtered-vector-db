# Day 14

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 14 · A — Query planner v1

**Learn.** A query planner decides how to run a query before running it, like choosing
between walking and driving based on distance. Here the question is: given how many
vectors pass the filter, which of the four strategies (and which ef) is fastest while still
reaching the recall target? Because every filter becomes a bitmap, you know the exact
count for free. The usual hard part of planning, estimating that count, disappears.
Planner v1 is a lookup table built from your measured sweeps. For each selectivity bucket
it stores the cheapest setting that still reaches recall ≥ 0.90. Use measured time, not “DCs
× a constant”, because bitmap work and cache misses differ between strategies.
Don’t grade yourself on the answer key. Build the table from half the queries and test it on
the other half. Why estimates fail under correlation: “10% pass overall” can mean “0% pass
near this query”. Planner v2 deals with that tomorrow. Read: CMU 15-445 (Andy Pavlo)
lectures on query planning & optimization.

**Build.** Planner v1 = lookup table built from measured latency and recall per (strategy,
selectivity bucket, ef); fallback on budget hit or < min(k, |S|) results; fit_cost.py fits the
DC model as a diagnostic.




**Tasks.**
Split the queries 50/50: one half to build the table, one half to test it
Build the lookup table from Day 13 data: per (strategy, selectivity bucket, ef),
measured latency and recall
Planner v1: pick the lowest-latency config that meets the recall target; interpolate
between buckets in log-selectivity
Fallback: budget hit, or fewer than min(k, |S|) results → rerun as pre-filter
fit_cost.py : fit the DC model as a diagnostic (pre ≈ |S|; permissive ≈ c₁·ef/s^α)

Check: independent regime, held-out queries, QPS ≥ 85% of the best fixed strategy at
every s with recall@10 ≥ 0.90

**Done when.** Independent regime, held-out queries: planner QPS ≥ 85% of the best fixed
strategy at every s, with recall@10 ≥ 0.90.

## Day 14 · B — Compaction

**Learn.** Nothing new to read. Compaction cleans up after deletes. Rather than patching
the graph, build a fresh index from only the live vectors (new dense NodeIds, remapped id
map), save it as a snapshot, then swap it in.
The new snapshot plus the WAL rotation is the single commit point. A crash before it
leaves the old state, and a crash after it leaves the new state, never a mix of the two.
Compact() takes writer_mutex first, then shared_mutex exclusively, like Checkpoint.

The whole rebuild runs under those locks, so on 1M vectors the DB is blocked for the full
build time (10+ minutes single-threaded). That’s fine for a learning project, but test on
100k and say it in the README.

**Build.** Compact() : under writer_mutex → shared_mutex (exclusive), rebuild from live
vectors, new snapshot, swap, rotate WAL.

**Tasks.**
Compact() : acquire writer_mutex , then shared_mutex exclusively; rebuild from live

vectors only (new NodeIds, remapped id map); write a new snapshot, swap, rotate the
WAL
Tests at 100k: 40% deletes + compact → recall within 0.01 of a fresh build; snapshot
~40% smaller; 100 crash runs during compaction all recover
Note the blocking behaviour for the README




**Done when.** After 40% deletes + compact: recall within 0.01 of a fresh build, snapshot
~40% smaller; 100 crash runs during compaction all recover.
