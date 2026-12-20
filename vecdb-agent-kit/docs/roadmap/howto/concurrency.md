# How-to: Concurrency

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

**Approach.** One writer_mutex and one std::shared_mutex in VecDB, with a fixed lock
order: always writer_mutex → shared_mutex , never the reverse. Search takes
shared_lock on shared_mutex . Insert and Remove hold writer_mutex across the
duplicate/NotFound check, WAL append and Sync, and take unique_lock on
shared_mutex only for the short in-memory apply, so log order still equals apply order
and readers never stall for a disk flush. Checkpoint and Compact take writer_mutex
first, then unique_lock on shared_mutex , so they never race with WalWriter and never
snapshot an LSN whose apply hasn’t finished. Visited pools are per thread (a small pool
guarded by a mutex, or thread_local ). Readers block during the apply step, a
checkpoint or a compaction, which is fine for a learning project; say so in the README.
Never take the shared lock and then try to upgrade it: std::shared_mutex has no atomic
upgrade, and a writer slips in between. Stretch: keep reads running during Checkpoint by
holding writer_mutex (which already excludes writers) plus a shared_lock for the
whole checkpoint instead of the exclusive lock.

**Pitfalls.** Mutable state hidden in a const search method (stats counters, visited arrays, a
cached bitset). shared_mutex writer starvation under heavy read load. False sharing on
per-thread counters (pad to 64 bytes). NUMA effects at high thread counts: pin with
numactl and report it. Taking the two mutexes in the opposite order anywhere
(deadlock).

**Test.** TSan stress test (Day 13), including Checkpoint concurrent with inserts and zero lost
acked records after recovery; QPS vs threads (Day 15) should scale nearly linearly up to
the physical cores of one socket.
