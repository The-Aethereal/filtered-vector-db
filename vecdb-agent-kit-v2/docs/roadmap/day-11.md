# Day 11

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 11 · A — Runtime dispatch, prefetch and integration

**Learn.** Plugging the fast kernels into real searches.

• Runtime dispatch. At startup, ask the CPU what it supports
( __builtin_cpu_supports("avx2") and "fma" ) and pick the matching function. The
same binary then runs everywhere and uses AVX2 when it can.



• Prefetching. _mm_prefetch tells the CPU “I’ll need this memory soon”, so the next
neighbor’s vector is already in cache when you reach it. At 128 dimensions, waiting on
memory costs about as much as the arithmetic, which is why prefetch helps.

• perf stat counters (IPC, cache misses) show what changed, before and after.
FMA rounds once where scalar code rounds twice, so near-ties can come out in a
different order. Compare recall and top-10 overlap, not identical ids. Expect a bigger win
on 960-d GIST than on 128-d SIFT. Read: Brendan Gregg’s perf examples page.

**Build.** Runtime dispatch; integrate kernels; _mm_prefetch of the next neighbor’s vector.

**Tasks.**
Runtime dispatch: detect_simd() picks the scalar or AVX2 kernel at startup
Use the kernels in HNSW build and search
Add _mm_prefetch of the next neighbor’s vector in search
Measure with perf stat (IPC, cache misses), before and after
Check the targets: SIFT1M, ef=100, single thread: QPS ≥ 1.5× scalar; recall within
0.002; ≥ 99% top-10 overlap. GIST100k: ≥ 2.5×

**Done when.** SIFT1M ef=100 single-thread QPS ≥ 1.5× the scalar build, recall within 0.002
and ≥ 99% top-10 overlap; GIST100k ≥ 2.5×.

## Day 11 · B (crossover) — Tombstones and deletes

**Learn.** Crossover day. You go inside the graph. Read A’s HNSW code until you can explain
insert and search yourself.
Tombstones. Properly deleting a node from an HNSW graph (repairing everyone’s links) is
research-level work. Instead, mark it deleted in a bitmap and treat “not deleted” as one
more filter: pass = filter AND NOT tombstones. The node stays in the graph as a stepping
stone but is never returned. The key insight: lots of deletes damage the graph’s
connectivity in the same way as a low-selectivity filter.
The id map links the user’s ids (VecId) to internal rows (NodeId). When Open() rebuilds it,
skip tombstoned nodes; otherwise re-inserting a deleted id wrongly fails with
AlreadyExists. A re-inserted id always gets a new NodeId. Read: A’s HNSW code; Section
5, “Deletes and compaction”.

**Build.** Tombstones (Roaring), DELETE records, id map (rebuilt on Open() skipping
tombstoned nodes), pass = filter AND NOT tombstones; tombstones in snapshot; Remove
of an unknown/deleted id → NotFound, not logged.




**Tasks.**
Read A’s HNSW code (insert, search_layer , neighbor selection)
Tombstones as a Roaring bitmap; Remove() writes a DELETE WAL record; an
unknown or already-deleted id returns NotFound and writes no WAL record
Every strategy uses pass = filter AND NOT tombstones
Id map (VecId ↔ NodeId), rebuilt on Open() skipping tombstoned nodes; save
tombstones in the snapshot
Tests: delete a random 30% → live-set recall@10 ≥ 0.90 at ef=100; a deleted id is never
returned over 10k queries; delete → reopen → re-insert the same id succeeds;
removing an unknown or already-deleted id returns NotFound and writes no WAL
record; deletes survive the crash harness

**Done when.** Delete random 30% → live-set recall@10 ≥ 0.90 at ef=100; a deleted id is never
returned over 10k queries; delete → reopen → re-insert the same id succeeds; deletes
survive the crash harness.
