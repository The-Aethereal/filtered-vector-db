# Review: storage + db layer (2026-12-20, branch wt-t32)

Scope: `src/storage/{wal_writer,wal_reader,snapshot,fault_env,posix_env}.cc`, `src/db/db.cc`, checked against
`docs/wal_format.md`, `docs/snapshot_format.md`, ARCHITECTURE "Write ordering and lock order" / "Reader rule",
and the wal-recovery / snapshot-checkpoint how-tos. Review by reading only; nothing was built or run
(no cmake on the shared box). Line numbers are for the tree after the fixes below.
Severity: bug = wrong behaviour reachable in normal use or a crash; risk = needs unusual input or timing;
nit = low impact. "FIXED" = changed in this commit, with a test in `tests/unit/test_review_regressions.cc`.

What looks right (checked, no finding): header Sync -> SyncDir before first ack (wal_writer.cc Create);
Append/Sync failure poisons writer and DB, no fsync retry; Checkpoint order (Sync WAL -> snapshot ->
new segment -> retention) matches the how-to; snapshot write path snap.tmp Sync -> Close -> Rename ->
SyncDir; retention keeps every segment newer than the older kept snapshot and never deletes the newest
segment; LSN is never reused (next_lsn = max(snapshot lsn, WAL last lsn) + 1, always a new segment);
reader rule steps 1-4 incl. the 9+MAX bound and the later-valid-record scan; integer arithmetic in the
reader, snapshot table and HNSW load (sizes are checked against file size / meta before allocating); no
signed-shift or alignment UB found (byte-wise decode everywhere).

## Findings

### 1. [bug, FIXED] Torn-tail truncate is never fsynced - `wal_reader.cc:285` (ReplayWal)
`env->Truncate()` shrinks the newest segment, then `VecDB::Open` creates a NEW segment at last_lsn+1, which
makes the truncated one an older segment. A truncate is a metadata change that is only durable after fsync.
Scenario: crash leaves a torn record in wal-1; recovery truncates it (not synced), opens wal-N, acks 100
records (EveryRecord, so wal-N is synced), power loss. The truncate is lost, the torn bytes are back in
wal-1, which is no longer the newest segment -> `Open` fails with "torn tail in an older segment", and
the 100 acked records are unreachable. `FaultInjectionEnv::Truncate` (fault_env.cc:148) treats truncates
as instantly durable, so no existing test could see it (see finding 9).
Fix (applied): after Truncate, `NewAppendableFile` + `Sync` + `Close`; failure is returned.
Test: `TornTailTruncateIsSynced`.

### 2. [bug, FIXED] Opening with wrong Options renames good snapshots to `*.bad` - `db.cc:142-144, 203-210`
`LoadSnapshot` reported a dim / metric / schema-count mismatch as `Corruption`; `Recover` renames every
snapshot that fails with a non-IOError status to `*.bad` and moves on. Scenario: user opens a dim-128 DB
with `Options::dim = 64` (typo). Every snapshot is quarantined, the WAL replay then fails (header dim or,
after retention, a missing prefix), and the later correct open cannot find any snapshot; with retention
having deleted the early WAL segments the data is unrecoverable without manual renames.
Fix (applied): mismatches are `InvalidArgument`, and `Recover` returns it immediately without renaming
anything or falling back. Test: `WrongOptionsDoNotQuarantineSnapshot`.

### 3. [bug, FIXED] `std::stoull` on 20-digit names throws - `db.cc:38,46`, `wal_reader.cc:234`
`wal-99999999999999999999.log` / `snap-...` pass the "20 digits" check but overflow u64, so `stoull`
throws `std::out_of_range` out of `VecDB::Open` (project rule: no exceptions for expected errors; a stray
file in the DB dir must not crash the process).
Fix (applied): `std::from_chars`; a name that does not parse is ignored. Test: `HugeLsnInFileNameIsIgnored`.

### 4. [risk] No directory lock - `db.cc` Open (~line 290-325)
Nothing prevents two `VecDB` instances (or processes) on one dir. Both would recover, then create
`wal-<same lsn>.log` with O_TRUNC, interleave appends and share `snap.tmp`. Result: silent corruption /
lost acked records. Suggested fix: `flock(LOCK)`-style `<dir>/LOCK` held for the DB lifetime (needs an
Env addition, so additive Env change + A/B approval; not done).

### 5. [risk] Clean close does not fsync under EveryN/None - `db.cc:288` (`~VecDB = default`), `wal_writer.cc` dtor
By design "no sync", but a clean `Close` followed by power loss loses up to N-1 (EveryN) or all (None)
acked records even though the user shut down gracefully. Suggested fix: `~Impl` / `~VecDB` calls
`wal->Sync()` (ignore error) before dropping the writer. Not applied: a policy decision for the team.

### 6. [risk] Snapshot schema / HNSW params are taken from the file, not checked against Options - `db.cc:132-146`
Only the attribute COUNT is compared. A snapshot written with `{"a","b"}` opened with `{"b","a"}` loads
fine (`MetadataStore::load` builds its own Schema), so filters silently mean the wrong attribute; also
`Options::hnsw` (M, ef_construction, seed) is ignored for a loaded index while WAL-replayed nodes use the
snapshot's params (that is the correct way to stay deterministic, but it should be documented).
Suggested fix: add a `MetadataStore::schema()` accessor and compare names (InvalidArgument).

### 7. [risk] `MetadataStore::load` result is not cross-checked against the node count - `db.cc:129-166`
Column lengths and inverted-bitmap members are not validated against `n` (CRCs only prove bytes are as
written). A bitmap member >= n is harmless for `contains`, but a column longer than n silently shifts
into slots later nodes will use. No crash found (`get` bounds-checks, `put` resizes); a consistency check
(`col.size() <= n`, `bitmap.maximum() < n`) would turn a latent logic error into a Corruption fallback.

### 8. [risk] `FileSize()` failure is indistinguishable from an empty file - `posix_env.cc:114`, `snapshot.cc:93`
`stat` failure returns 0. In `SectionReader::open` this makes a transient stat error look like
"snapshot size mismatch" = Corruption, so `Recover` renames the snapshot to `.bad` (db.cc:206). Same
mechanism, different trigger as finding 2. Suggested fix: treat `FileSize == 0 && head read succeeded`
as an IOError (cheap check right after the header read), or make `FileSize` return Result.

### 9. [risk] FaultInjectionEnv models truncate and O_TRUNC as durable - `fault_env.cc:148-157, 113-129`
`Truncate` lowers `synced` immediately, and `NewWritableFile(existing)` resets state to len=synced=0
without a pending "old content comes back" op. Real POSIX needs fsync for both. This is why finding 1
was invisible to the Day 10 power-loss loop. Suggested fix: record a pending op (like `kRemove`) that
restores the old durable bytes on power loss until the file is Synced. Not applied (model change, needs
its own tests).

### 10. [risk] `Open` rejects neither a huge `dim` nor a schema with > kMaxAttrs attributes - `db.cc:~291`
wal_format.md says DB::Open rejects > 16 attributes; it does not (only per-insert `attrs.size() > 16` is
checked, `Validate`). With a 20-attribute schema a record can still carry only 16 pairs, so attributes
17-20 can never be logged together with all others. Also `payload_len` is cast to u32 in
`wal_writer.cc` (`static_cast<uint32_t>(payload.size())`); for dim > ~1.07e9 it would wrap. Suggested
fix: `Open` returns InvalidArgument for `schema.attrs.size() > kMaxAttrs` and for `dim > 1u << 16`
(HNSW load already refuses dim > 65536, so such a DB could never be checkpointed/recovered anyway).

### 11. [risk] Retention error masks a successful Checkpoint - `db.cc:~425` (`return d.Retention()`)
The snapshot and the new segment are already durable when retention fails (e.g. EIO on unlink); the
caller sees an error and may treat the checkpoint as failed. Suggested fix: log and return OK (extra
files are harmless), or document the contract.

### 12. [nit] WAL read buffer sized by FileSize - `wal_reader.cc:106`
A segment is read whole into memory; with no checkpoints a multi-GB segment means a multi-GB buffer
(and `resize` zero-fills it). Fine for the project scale; Checkpoint is the bound.

### 13. [nit] `Replay()` can mutate disk, then be retried with an older snapshot - `db.cc:~200-225`
If replay after snapshot A fails after truncating/deleting a torn newest segment, the fallback retries
with snapshot B on the already-cleaned dir. Deterministic and harmless, noted for completeness.

### 14. [nit] PosixEnv - `posix_env.cc:36-42, 48, 123-126`
`write()` returning 0 with `left > 0` would spin; Sync comment is mis-indented; `SyncDir`'s `open`
does not retry on EINTR (the other opens do); `Truncate` casts u64 to `off_t` unchecked. None reachable
in normal operation.

### 15. [nit] Parent directory of the DB dir is not fsynced after `create_directories` - `db.cc:311`
A brand-new DB dir could vanish with its first segment after power loss. Nothing was acked that the
user could rely on beyond the first record, so low impact; fix is one `SyncDir(parent)` in Open.

## Fixes in this commit
1. `wal_reader.cc`: fsync the segment after the torn-tail truncate.
2. `db.cc`: option mismatch is `InvalidArgument`, returned immediately, snapshots never renamed for it.
3. `db.cc`, `wal_reader.cc`: `from_chars` instead of `stoull` for file names.
Tests (new): `tests/unit/test_review_regressions.cc`, added to CMakeLists.txt. They were only
syntax-checked (-Werror clean); run `ctest -R ReviewRegressions` after the next full build.
