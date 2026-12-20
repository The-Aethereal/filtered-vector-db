# 0008 — Snapshot format, atomic write, no mmap, keep 2 snapshots

Date: 2026-12-20 · Status: accepted

**Decision.** Snapshots (docs/snapshot_format.md) are sections with CRCs. Writing is `snap.tmp` → fsync →
rename to `snap-<last_lsn>.bin` → fsync dir. Loading reads into memory; no mmap. Retention keeps the 2 newest
snapshots and every WAL segment with a record newer than the older kept snapshot (with one snapshot, all
segments).

**Why.** Rename after fsync makes a snapshot appear whole or not at all. A read-only mapping cannot be
appended to by the index. Two snapshots give recovery a fallback if the newest fails its CRCs.

**Consequence.** Startup copies the snapshot into RAM. Disk use is about two snapshots plus the WAL since the
older one. Retention runs only after the new snapshot is durable.
