# How-to: Deletes and compaction

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

**Approach.** Remove(VecId) of an unknown or already-deleted id returns NotFound before
logging and writes no WAL record. Otherwise a delete sets a bit in the tombstone bitmap
and writes a DELETE record. Search treats tombstones as one more filter: pass = filter
AND NOT tombstones. That’s the main insight: heavy deletes cause the same
connectivity damage as low selectivity. Compaction rebuilds a fresh index from live
vectors (new dense NodeIds, remapped id map), writes a snapshot, then swaps. It runs
under writer_mutex → shared_mutex (exclusive), so it blocks the DB for the whole
rebuild (10+ minutes at 1M single-threaded): test it at 100k and state the blocking in the
README. Building the new index from a frozen copy outside the lock is a post-project
exercise.

**Pitfalls.** The entry point itself can be deleted: keep routing through it (it’s still in the
graph) but never return it. Re-inserting a deleted external id must create a new NodeId.
When Open() rebuilds the VecId → NodeId map from the snapshot’s NodeId → VecId
array, skip tombstoned nodes, or that re-insert wrongly returns AlreadyExists.
Compaction must be atomic from recovery’s point of view: the new snapshot plus WAL
rotation is the commit point.

**Test.** Property test: deleted ids never appear; live-set recall vs brute force over live
vectors; crash during compaction.
