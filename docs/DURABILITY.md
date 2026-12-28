# Durability guarantees and crash testing

Scope: what `VecDB` promises about acknowledged writes after a crash, what it does not, and what
evidence backs each claim. Formats: [wal_format.md](wal_format.md), [snapshot_format.md](snapshot_format.md).
"Acked" means `Insert`/`Delete` returned OK. Two failure kinds are kept apart throughout:

* **Process crash** (`kill -9`, abort, OOM kill): the OS survives, so every byte passed to
  `write()` is still in the page cache and ends up on disk.
* **Power loss / OS crash**: bytes not yet fsynced may be lost.

`kill -9` alone proves nothing about fsync: the page cache hides every missing fsync. Fsync
ordering is therefore tested separately (RecordingEnv, FaultInjectionEnv), not by killing processes.

## 1. Guarantees per SyncPolicy

Write path: lock -> WAL append (-> fsync, per policy) -> apply to memory -> ack.

| Policy | Process crash (`kill -9`) | Power loss |
|---|---|---|
| `EveryRecord` | acked => durable. No acked record is lost. | acked => durable. No acked record is lost. |
| `EveryN` (`kWalSyncEveryN = 32`, `src/storage/wal.h`) | acked => applied and in the WAL file. No acked record is lost. | At most 31 of the newest acked records may vanish (fsync happens when 32 are unsynced). Everything before the last fsync survives. |
| `None` | No acked record is lost. | Nothing is promised beyond the last explicit `Sync`/`Checkpoint`; any suffix of acked records may vanish. |

Common to all policies:

* **No phantoms, no reordering.** After recovery the state is exactly a prefix of the acked
  sequence (by LSN, no gaps), plus possibly un-acked records that reached the file whole. A lost
  record never leaves a hole with later records present, because the WAL reader refuses to skip
  (section 3).
* **Un-acked writes** (call in flight at crash) may or may not survive; either is allowed.
* **Checkpoint** first syncs the WAL, so a checkpoint makes everything acked so far durable under
  any policy. By default one starts by itself after 10,000 writes (`Options::checkpoint_every`). A bulk build (many inserts under `EveryN`/`None`) is **not durable until its final
  checkpoint**.
* **`InsertBatch`** shares one fsync. Under `EveryRecord`, OK means that every item is durable. It is not atomic: a crash in
  the middle leaves the first items of the batch in order, possibly none or all (`TornBatchLeavesAPrefix`).
* **Recovery is deterministic**: snapshot + WAL replay gives an index byte-identical to a run
  that never crashed (`CheckpointTest.SnapshotPlusWalReplayIsByteIdenticalToNoCrashRun`).

## 2. Poisoned state, and why a failed fsync is never retried

Any `Append` or `Sync` I/O error **poisons** the WAL writer and the DB (`Impl::poison`). From then
on every write and `Checkpoint` returns the stored error; nothing more is written. The only way
out is to close and reopen, which runs recovery from what is actually on disk. Reads are not part of the guarantee: a poisoned DB should be
reopened, not queried. Rejected input (bad dim, unsorted attrs) is `InvalidArgument` and does
**not** poison.

Why no retry (the "fsyncgate" lesson, PostgreSQL 2018): after a failed `fsync`, Linux may mark the
dirty pages clean and drop the error. A second `fsync` can then succeed although the data never
reached disk, so a retry would turn a lost write into an acked one. We treat the file's content as
unknown after a failed fsync and let recovery decide. A failed Append is treated the same way
(a short write may have left a partial record, which recovery sees as a torn tail).

If `Checkpoint` fails while writing the snapshot, the WAL is untouched and still valid, so the DB
is **not** poisoned; a failure creating the next WAL segment poisons it.

## 3. WAL reader rule (torn tail vs corruption)

Full spec: wal_format.md section 5. Summary of the distinctions that matter:

* **Torn tail** = a crash mid-append. Allowed only at the very end of the **newest** segment: the
  last record is short of EOF or fails its CRC, and either it reaches EOF or only zero bytes follow
  (filesystems extend files before data lands). The tail is truncated and appending continues. LSNs
  are never reused.
* **Corruption** = anything else: a bad record with non-zero bytes after it, any bad ending in an
  older segment, a CRC-valid record with an invalid body (wrong type, size, unsorted attrs, LSN
  not previous+1), an LSN gap between segments, a bad header. `Open` fails with `Corruption` and the
  offset. The reader never skips or drops a record in the middle, since that would silently lose
  acked data.
* **Length-field bit-flip trap.** If one bit of `payload_len` flips to a huge value, a naive
  reader decides "record extends past EOF = torn tail" and silently drops every good record after
  it. Rules: `payload_len > MAX_RECORD_BYTES` is corruption unless fewer than
  `9 + MAX_RECORD_BYTES` bytes remain; and before accepting any torn tail, its non-zero part must
  fit in one maximal record and a scan of it must find no CRC-valid record with a higher LSN.
  Truncation and bit-flip tests cover every offset/bit (section 7).
* **Zero-filled tails.** A torn record followed only by zeros is a torn tail (file extended, data not
  written); trailing zeros do not count towards the "one partial record" size limit. A newest
  segment with < 28 bytes or all zeros means nothing in it was acked; it is deleted and recreated.
  An all-zero header followed by data is corruption.
* The CRC covers `payload_len`, `type` and payload, so a flipped length is detected by CRC as well.

## 4. Snapshot commit protocol, retention, fallback

`Checkpoint()` order (`VecDB::Checkpoint`, `SectionWriter::commit`):

1. `wal->Sync()` (everything the snapshot covers is in the WAL first).
2. Write `snap.tmp` -> `Sync` -> `Close` -> `Rename` to `snap-<last_lsn:020>.bin` -> `SyncDir`.
   The snapshot exists only after the rename is durable; a half-written `snap.tmp` is never read.
3. Create the new WAL segment at `last_lsn + 1` (header `Sync`, then `SyncDir`). Skipped if the
   open segment has no records.
4. **Only then** delete old files (retention), then `SyncDir`.

`Compact()` follows the same order with the rebuilt index: its snapshot is the commit point, and only then do searches see
the new index. If the snapshot fails, nothing has changed. Neither operation blocks searches (ADR 0016).

Retention keeps the **2 newest snapshots** and every WAL segment holding a record newer than the
*older* kept snapshot. With one snapshot, all segments are kept (fallback = replay from LSN 1).
Deleting is always last, so a crash at any point leaves either the old state or the new one, never
neither.

Every section and the header/table are CRC32C-checked. A snapshot that fails to load for a
non-I/O reason is renamed `*.bad` (so retention never counts it) and recovery falls back to the
previous snapshot plus its retained WAL, finally to no snapshot and the whole WAL. An I/O error
while reading does not rename.

## 5. Recovery algorithm (`Impl::Recover`)

0. Read the settings (`vecdb.meta`, else the newest readable snapshot) and compare them with what the
   caller passed ([settings_format.md](settings_format.md)). After a successful recovery the file is written if it
   was missing: synced, renamed and directory-synced before the new WAL segment exists.
1. List the directory; collect `snap-*.bin`, sort newest first.
2. For each snapshot: reset memory, load it (checks dim, metric, attribute names, node count, live bitmap,
   LSN in header equals LSN in db meta). On failure: log, rename to `.bad` (unless I/O error), try
   the next older one.
3. `ReplayWal(from = snapshot lsn)`: walk segments in name (= LSN) order, apply the reader rule,
   require no LSN gaps, skip records <= snapshot LSN, apply the rest through the normal apply
   path. A torn tail in the newest segment is truncated; a torn header-only newest segment is
   deleted and the dir synced.
4. If replay fails for this snapshot, try the next older one (its WAL is retained).
5. If no snapshot works, reset and replay the whole WAL from LSN 1.
6. If that fails too, `Open` returns the error (Corruption). It never opens with silently missing data.
7. A new WAL segment (or the truncated newest one) is opened for appending at `last_lsn + 1`.

## Backups

A snapshot never changes once it has its final name and holds everything (settings included), so copying the newest
`snap-*.bin` and `vecdb.meta` gives a complete database, also while the original is in use. `vecdb backup --dir D --to E` does that
and then opens the copy, which checks every checksum. It contains the state of the last checkpoint: run `Checkpoint()` first
to include the latest writes. Copying a whole directory is safe only while no program has it open.

## 6. What is NOT guaranteed

* **Real power loss, out-of-order persistence.** Real disks and filesystems may persist unsynced
  pages in any order and tear writes at sector/page granularity. Our simulator only models "synced
  prefix + random contiguous prefix of unsynced bytes" per file (append-only model) and undoes
  un-`SyncDir`ed creates/renames/removes. The CRC-and-torn-tail rule is designed to tolerate more,
  but it was not tested against reordering.
* **Disks and firmware that lie** about flush completion (volatile write caches ignoring flush,
  some consumer SSDs/USB bridges), and bit rot on data already synced (detected by CRC, not
  repaired).
* **Network file systems (NFS, SMB, sshfs)**: close-to-open semantics, `fsync`/`rename` atomicity and
  directory-sync behaviour differ. Unsupported.
* **macOS without `F_FULLFSYNC`**: plain `fsync` there reaches the drive, not through its cache.
  `src/storage/posix_env.cc` issues `F_FULLFSYNC` first on Apple platforms, but that path has never
  been tested on a Mac with a power cut, and drives may still ignore it. WSL2 / Linux ext4 are the
  tested targets, and even there nothing was tested with a real power cut.
* Two `VecDB` objects or processes on one directory: the second `Open` fails (`LOCK`, `flock`). `flock` is not
  reliable on network file systems.
* Durability of un-checkpointed bulk builds, and of `EveryN`/`None` acks under power loss (section 1).

## 7. Test evidence

Unit tests (all under `tests/unit/`; each name is a GoogleTest `Suite.Test`):

| File | What it proves |
|---|---|
| `test_wal_writer.cc` | Bytes match the hand-annotated worked example in wal_format.md; 10k-record round trip; `CallOrderEveryRecord`: append then fsync before ack; `EveryNSyncsInBatches` and `NonePolicyNeverSyncsImplicitly` (policy semantics); sync failure, explicit-sync failure and append failure poison the writer; invalid arguments do not; CRC32C check value. |
| `test_wal_reader.cc` | Truncation at every offset of the last three records recovers the complete prefix; **every** single-bit flip of the `payload_len` of record 5 and of the second-to-last record is corruption (not torn tail); bad last record followed only by zeros = torn tail; bad record followed by a valid one = corruption; CRC-valid wrong-LSN record = corruption even at EOF; header problems; replay across segments truncates the newest torn tail only, bad ending in an older segment and LSN gaps are corruption; torn-header segment is deleted; replay stops on apply error. |
| `test_fault_env.cc` | The simulator itself: unsynced appends vanish; keep-prefix is a deterministic prefix; new file needs `SyncDir`; rename/remove without `SyncDir` revert, with `SyncDir` stay; injected sync/append failure poisons the WAL; `FailAfterN` counting. |
| `test_env.cc` | Real `Env`: write/sync/reopen, rename over existing, `SyncDir`, truncate/list/remove, 1 GiB streaming read; `RecordingEnvLogsEveryCallInOrder`. |
| `test_snapshot.cc` | Section round trip; flipped section byte = Corruption on read; flipped header/table byte fails open; `CommitCallOrder` (Sync, Close, Rename, SyncDir) via RecordingEnv; `CommitSurvivesPowerLoss`; `FailedSyncLeavesNoSnapshot`; HNSW and metadata snapshots byte-identical after round trip with identical search results. |
| `test_checkpoint.cc` | Snapshot + WAL replay byte-identical to a no-crash run; corrupt newest snapshot falls back to previous + retained WAL; single corrupted snapshot recovers from the whole WAL; retention keeps 2 snapshots and needed segments; `RecordingEnvShowsDurableOrderBeforeAnyDeletion`; `PowerLossDuringCheckpointKeepsEverySyncedRecord`; `PowerLossAroundSnapshotDirSyncKeepsEverySyncedRecord`; WAL sync failure poisons and writes no snapshot; poisoned DB refuses checkpoint. |
| `test_db.cc` | End to end: reopen gives identical results (Gate 1); `TornTailOnReopen`; `PoisonOnSyncFailureThenRecover` and `PoisonOnAppendFailure`; restarting twice chains segments. |

Measured (2026-12-20, i9-13900H laptop, WSL2 Ubuntu, ext4 inside `~`, release build):

* **kill -9 crash harness** (`tools/crash_harness.cc`, `scripts/crash_loop.sh`). A child process
  inserts/removes/checkpoints (EveryRecord) and reports each op before and after its ack over a
  pipe; the parent SIGKILLs it at a random moment, reopens in-process and checks every acked record
  (exact `Strategy::Pre` lookup), no phantom ids, acked removes absent.
  **Result: 500 runs at dim 16 + 20 at dim 128, 114,131 acked ops, 2,281 acked checkpoints,
  37 kills landed inside Checkpoint — 0 lost, 0 phantom: PASS.**
* **Power-loss loop** (`tools/powerloss_loop.cc`, `tools/powerloss_lib.h`). Random workloads on
  `FaultInjectionEnv` under EveryRecord and EveryN, random injected sync/append failures, then
  `SimulatePowerLoss(seed)`; the recovered live set must equal the model after some prefix of the
  attempted ops that is ≥ everything guaranteed durable.
  **Result: 1,000 iterations × 2 policies, 0 violations (605 s): PASS.**

The published claim is limited to: with `EveryRecord`, acked writes survive process crash
(500 kill -9 runs) and simulated power loss (1,000 fault-injection runs), fsync ordering checked
call by call by a recording Env. Not tested: real power loss, disk firmware lying about flushes,
network file systems.

## Repeated on 1.0.1 (WAL header v3, 2026-12-26)

| Check | Result |
|---|---|
| `crash_harness` 150 runs at dim 16 (seed 101) + 20 at dim 128 (seed 102) | 7,219 acked ops, 4 kills inside a checkpoint, 0 violations |
| `powerloss_loop` 4 x 250 iterations (seeds 1000 to 4000) x 2 policies | 0 violations |
| `gate1 --dataset sift100k --queries 1000 --sync none` | PASS, results identical after replay |
