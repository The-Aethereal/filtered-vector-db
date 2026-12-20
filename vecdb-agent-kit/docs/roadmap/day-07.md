# Day 7

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 7 · ↔ — VecDB v0, Gate 1 and teach-back

**Learn.** Teach-back. The best test of understanding is explaining it. At a whiteboard, A
explains the WAL reader to B (why torn tail vs corruption), and B explains HNSW insert to
A (levels, the heuristic, back-links). Keep asking “why?” until one of you can’t answer;
those gaps are what to read next.
Write first, then apply. Every insert is written to the WAL and fsynced before memory
changes. The “OK” you return means “it’s in the log”, so recovery can always rebuild
anything you acknowledged. If the WAL Append or Sync fails, or applying the change fails
after the record is already safe on disk, the database marks itself poisoned: every later
call returns that error until you reopen, and recovery then truncates the torn tail or
replays the record.

**Build.** VecDB v0: Open() replays the WAL; Insert is WAL-then-apply, with the poisoned
state on apply failure or on WAL Append/Sync failure. Buffer for whatever slipped.

**Tasks.**
Build VecDB v0: Open() replays the WAL into the index and metadata; Insert: lock →
duplicate check (AlreadyExists) → WAL append → Sync → apply → return OK;
poisoned state if apply fails after the sync or if the WAL Append/Sync itself fails
Gate 1 test: insert 100k with the WAL, exit without a checkpoint, reopen → identical
results on 1,000 queries (same ids, same order)
Teach-back session at a whiteboard (A: WAL reader; B: HNSW insert)
Catch up on anything that slipped (B: the cluster-regime GT, if it moved from Day 2)



Gate 1 decision: more than one day behind → take cuts 1–3 and record them in
docs/adr/


**Done when.** Gate 1: insert 100k with WAL, exit with no checkpoint, reopen: identical
results on 1,000 queries (same ids, same order). A explains the WAL reader to B, B
explains HNSW insert to A, at a whiteboard.
