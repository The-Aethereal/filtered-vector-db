# How-to: Durability: WAL and recovery

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

**Approach.** Two facts drive everything:
1. write() only copies bytes into the kernel page cache. If the process dies ( kill -9 ),
the kernel still writes them out. If the machine loses power, unsynced bytes are gone,
possibly with only part of a record on disk.
2. A new or renamed file isn’t durable until its directory is fsynced. So a new WAL
segment (including the first WAL of a new DB) is created → its header is written and
Synced → SyncDir → only then are records in it acked.
So: append the record, fsync according to SyncPolicy, then apply and ack. With
EveryRecord, an ack means durable. With EveryN or None, an ack means applied but not
yet durable: up to N−1 acked records can vanish on power loss (never on kill -9 ), so
power-loss tests check against the last synced LSN. Any WAL Append or Sync error
poisons the DB until reopen, and a failed fsync is never retried: after a failed fsync the
kernel may already have dropped the dirty pages, so a retry can report success without
the data on disk (PostgreSQL’s 2018 “fsyncgate”). If applying an already-synced record
fails, the DB is poisoned too; recovery then replays it. On recovery, apply the reader rule
(Architecture): only an allowed torn tail in the newest segment is truncated.
FaultInjectionEnv keeps the synced bytes plus a contiguous prefix of the unsynced bytes.
Under any SyncPolicy, complete unsynced records therefore stay complete and at most
one record is partly torn, so the reader’s 9 + MAX_RECORD_BYTES bound holds for



EveryN too. On real hardware, unsynced pages can persist out of order, so under EveryN a
real power cut could make the reader report Corruption; real power loss is outside what
this project tests.

**Pitfalls.** Building a record with memcpy of a struct (padding bytes, endianness): serialize
field by field. CRC over the header must exclude the CRC field itself. Treating mid-file
corruption as a torn tail silently loses acked data. The classic way it happens: a flipped bit
in payload_len makes a record seem to run past EOF. The MAX_RECORD_BYTES check
and the scan for a later valid record (Architecture) catch it. Reusing an LSN after
truncation. On macOS, fsync doesn’t flush the drive cache ( F_FULLFSYNC does). On NFS,
fsync semantics depend on mount options, which is why tests run on local disk.

**Test.** (1) Byte-offset truncation fuzz (Day 6). (2) Bit-flip fuzz: mid-file → Corruption, last
record → TornTail. (3) FaultInjectionEnv power-loss loop (Day 10), including a mode that
fails a chosen Sync. (4) RecordingEnv order checks: Append → Sync before every
EveryRecord ack; new-segment header Sync → SyncDir before its first ack; snap.tmp
Append → Sync → Rename → SyncDir before any snapshot or segment is deleted. That last
test is cheap, and it catches a missing fsync deterministically.
