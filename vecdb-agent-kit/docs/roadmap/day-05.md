# Day 5

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 5 · A — Heuristic selection (Alg. 4) and the first overnight SIFT1M build

**Learn.** Why simple selection isn’t enough. Yesterday you linked each new node to its M
closest neighbors. That sounds right, but on clustered data all M links point into the same
tight cluster and there is no road out.
The heuristic (Algorithm 4) skips a candidate if it is closer to a neighbor you already
picked than to the new node (“I can already reach it through my friend”). The freed slots
go to more distant neighbors in other directions, which keeps the long roads between
clusters. Those long roads matter even more with filters, because they keep the graph
connected when many nodes are filtered out. Use the heuristic both when connecting a
new node and when trimming an overfull list.
hnswlib as a referee. hnswlib is the standard implementation. Run it with the same
settings: if your recall is more than 0.02 below it, that’s a bug, not a design difference.
Overnight jobs. A 1M-vector build takes a while single-threaded, so submit it with sbatch
at the end of the day and check it tomorrow. Read: HNSW paper, Algorithm 4; hnswlib’s
hnswalg.h (only now that yours works).

**Build.** Heuristic selection in both connect and shrink; hnswlib_ref.py ; at end of day,
submit the first SIFT1M build as an overnight sbatch job.

**Tasks.**
Implement heuristic neighbor selection (Alg. 4); use it when connecting AND when
shrinking (a common bug is shrinking with simple selection)
scripts/hnswlib_ref.py : hnswlib on SIFT100k with the same M, efC and ef

Measure SIFT100k (M=16, efC=200): recall@10 ≥ 0.97 at ef=100 and ≥ 0.995 at ef=400;
within 0.02 of hnswlib; level-0 mean degree between M and M0, within a few % of
hnswlib; build time and memory (RSS) recorded in the results JSON
End of day: submit the first SIFT1M build as an overnight sbatch job

**Done when.** SIFT100k (M=16, efC=200): recall@10 ≥ 0.97 at ef=100 and ≥ 0.995 at ef=400;
within 0.02 of hnswlib at the same parameters; build time + RSS in results JSON.




## Day 5 · B — CRC32C and WalWriter

**Learn.** Checksums. A checksum is a short fingerprint computed from a block of data.
Store it next to the data; when you read the data back, compute it again. If the two don’t
match, the bytes were damaged (half-written, or a flipped bit). CRC32C is a fast 4-byte
checksum built to catch exactly these accidental errors. It is not meant to stop deliberate
tampering, which is why you don’t need a cryptographic hash. The usual version uses a
256-entry lookup table and handles one byte at a time. Modern x86 CPUs also have a
dedicated instruction for it (bonus).
The write-ahead log (WAL) is an append-only diary. Before you change anything in
memory, write a record describing the change and make it durable. After a crash, read the
diary and replay it. Each record holds its length, a checksum and a type, then the data.
SyncPolicy says how often to fsync. EveryRecord fsyncs after every record: safe, but
slower. EveryN is faster, but up to N−1 records you already acknowledged can vanish on a
power cut, and that must be written down. Read: Ross Williams, “A Painless Guide to CRC
Error Detection Algorithms”; LevelDB doc/log_format.md .

**Build.** Hand-written table CRC32C (bonus: SSE4.2 _mm_crc32_u64 ); WalWriter +
SyncPolicy (EveryRecord first; EveryN only with its weaker ack semantics documented); a
new segment is SyncDir-ed before its first ack; any Append/Sync error poisons the DB.

**Tasks.**
Table-driven CRC32C (bonus: an SSE4.2 _mm_crc32_u64 version); test
crc32c("123456789") == 0xE3069283

WalWriter: file header (magic VDBWAL01 , version, dim, first_lsn, header_crc); write
records field by field, little-endian (never memcpy a struct); the CRC covers
payload_len + type + payload
SyncPolicy: EveryRecord first; EveryN only with its weaker guarantee written down
New segment file: create → write + Sync the header → SyncDir → only then ack
records in it
Any Append or Sync error poisons the DB until reopen; never retry a failed fsync or an
append after a partial write
Tests: 10k-record round trip; RecordingEnv shows Append → Sync before every
EveryRecord ack, and header Sync → SyncDir before the first ack in a new segment;
hand-annotate a hexdump of a small WAL and check it against the spec; a FaultEnv
Sync error makes every later call fail




**Done when.** crc32c("123456789") == 0xE3069283 ; 10k-record round trip; RecordingEnv
shows Append → Sync before every EveryRecord ack; a hand-annotated hexdump
matches the spec; RecordingEnv shows header Sync → SyncDir before the first ack in a
new segment; a FaultEnv Sync error makes every later call fail.
