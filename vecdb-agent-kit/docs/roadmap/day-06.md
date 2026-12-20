# Day 6

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 6 · A (crossover) — WalReader and the replay loop

**Learn.** Crossover day. You step out of the index and write part of B’s storage code, so each
of you understands both halves. Read docs/wal_format.md carefully first.
The hard part is telling two kinds of bad record apart:

• A torn tail: the machine died mid-write, so the last record is incomplete. This is normal.
It is safe to cut it off, because a record that wasn’t fully written was never
acknowledged.

• Corruption: a damaged record in the middle of the file. You must refuse to open the
database. Cutting the file there would silently throw away good, acknowledged
records after it.
The rule: a bad record counts as a torn tail only if it is the very last thing in the file (nothing
after it, or only zero bytes). The catch is that “last thing in the file” is judged with the
record’s own length field, and that field can itself be damaged. One flipped high bit makes
record 5 of 1,000 claim to run past the end of the file, and a naive reader would drop 995
good records. So before calling anything a torn tail, look at the bytes that remain: if a valid
record (correct CRC, higher LSN) sits anywhere in them, it’s corruption. A genuine torn
tail is at most one partial record (FaultInjectionEnv keeps a contiguous prefix of unsynced
bytes), so a tail longer than 9 + MAX_RECORD_BYTES is corruption too. And only the
newest segment can have a torn tail; a bad ending in an older segment is corruption. Read:
B’s docs/wal_format.md ; LevelDB doc/log_format.md .

**Build.** WalReader implementing the reader rule (Section 3); replay loop; torn tail only in
the newest segment; LSNs continue without gaps across segments.

**Tasks.**
Implement WalReader with the reader rule, in order: fewer than 9 bytes left → torn tail;
payload_len > MAX_RECORD_BYTES → corruption, unless fewer than 9 +
MAX_RECORD_BYTES bytes remain from this header to EOF; short payload or bad
CRC as the last thing in the file → torn tail; bad record with any non-zero bytes after it
→ corruption, report the offset
Before accepting any torn tail: scan the remaining bytes for a record with a valid CRC
and a higher LSN; found → corruption; otherwise truncate to valid_bytes



A torn tail is allowed only in the newest segment; check that LSNs continue without
gaps across segments
Replay loop that feeds records into the index and metadata
Tests, all under ASan: 50-record WAL truncated at every byte offset in the last 3
records → recovers exactly the complete prefix; flipped bit in record 5’s payload_len →
Corruption; bad last record followed only by zero bytes → TornTail; bad record
followed by a valid one → Corruption; flipped high bit in the second-to-last record’s
payload_len → Corruption, not TornTail; bad record at the end of an older segment →
Corruption

**Done when.** For a 50-record WAL, truncation at every byte offset in the last 3 records
recovers exactly the complete prefix; a flipped bit in record 5’s payload_len → Corruption;
a bad last record followed only by zero bytes → TornTail; a bad record followed by a valid
one → Corruption; a flipped high bit in the second-to-last record’s payload_len →
Corruption; a bad ending in a non-newest segment → Corruption; all under ASan.

## Day 6 · B — Profiling and FaultInjectionEnv

**Learn.** Profiling. Don’t guess why code is slow; measure it.

• perf stat gives overall counters. IPC (instructions per CPU cycle) below about 1
often means the CPU is waiting on memory. It also counts cache misses.

• perf record -g samples where the program spends its time, with the chain of calls.
perf report lists the hottest functions.

• A flame graph draws that as stacked bars; the widest bars are where the time goes.
Build with -fno-omit-frame-pointer (already in the release preset) so call chains are
readable. If the cluster blocks perf, use valgrind --tool=callgrind or Intel VTune
instead.
FaultInjectionEnv is a fake file system that remembers, for each file, how many bytes were
really fsynced. Simulated power loss throws away everything unsynced (sometimes
keeping a random contiguous prefix of it, to mimic a half-written page) and undoes
renames whose directory was never synced. It is the only honest way to test where your
fsync calls are. Read: Brendan Gregg’s perf examples page; FlameGraph repo.

**Build.** Profile A’s build + search on SIFT100k; FaultInjectionEnv with the append-only
model (~150 lines).

**Tasks.**



Profile A’s build and search on SIFT100k: perf stat (IPC, cache misses); perf
record -g → flame graph; write docs/profiling/day06.md (top-5 hotspots and IPC)
Implement FaultInjectionEnv (~150 lines, append-only model): track the synced
length of each file; SimulatePowerLoss() keeps synced bytes + a random contiguous
prefix of the rest and reverts creates/renames whose directory wasn’t synced; add a
mode that fails a chosen Sync()
Tests: unsynced appends vanish after power loss, synced ones stay; a rename without
SyncDir reverts; a failed Sync poisons the DB
Check last night’s SIFT1M build: recall@10 ≥ 0.95 at ef=100

**Done when.** docs/profiling/day06.md lists top-5 hotspots and IPC; FaultEnv test:
unsynced appends vanish after SimulatePowerLoss() , synced ones stay, an un-dirsynced rename reverts. The overnight SIFT1M result: recall@10 ≥ 0.95 at ef=100.
