# How-to: Snapshot and checkpoint

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

**Approach.** Take writer_mutex , then shared_mutex exclusively (readers and writers
wait). Sync the current WAL segment first, so that even under EveryN the snapshot never
covers a record that no WAL holds. Write snap.tmp , fsync it, rename to snap-<lsn>.bin ,
fsync the directory. Then start a new WAL segment at lsn + 1 (header Sync → SyncDir
before acking records in it). Keep the previous snapshot as the fallback, and keep every
WAL segment with records newer than that previous snapshot; delete only snapshots and
segments older than it. Deleting segments “covered” by the new snapshot alone would
make the fallback useless. Recovery: pick the newest snapshot whose header, section
CRCs, footer and component load() calls (which return
Result<std::unique_ptr<...>> ) all verify, falling back to the older one otherwise →
replay all records with LSN > snapshot LSN.

**Pitfalls.** Deleting the old WAL before the new snapshot is durable. Writing the snapshot
while a writer mutates arrays, or while an Insert is mid-way through its WAL append (the
reason Checkpoint takes writer_mutex ). Re-seeding a running PRNG during recovery
(nodes inserted after the snapshot would draw different levels; the stateless level hash
avoids it). Non-deterministic serialization (e.g., iterating an unordered_map ) breaks the
byte-identical test. A crash between rename and directory fsync can leave either
snapshot visible after reboot, and recovery must handle both.




**Test.** Byte-identical round trip; corrupt-newest-snapshot fallback; crash harness with
checkpoints triggered at random; Checkpoint concurrent with inserts under TSan (Day
13).
