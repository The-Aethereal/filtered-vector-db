# 0007 — Poison the DB on WAL I/O failure; never retry fsync

Date: 2026-12-20 · Status: accepted

**Decision.** Any WAL `Append` or `Sync` error poisons the writer and the DB: later writes return the stored
error until reopen. A failed fsync is not retried.

**Why.** After a failed fsync the kernel may drop the dirty pages and report success on retry, so a retry can
ack data that is not on disk. We cannot know what reached disk; recovery on reopen is the only safe check.

**Consequence.** A transient I/O error costs a restart, and unsynced records may be lost, but nothing false is
acked. Fault-injection tests (`fault_env`) cover this path. Durability by SyncPolicy is in docs/wal_format.md §6.
