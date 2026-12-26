# WAL format, v3 (v1: Day 4 · B spec, approved by A, 2026-12-20; v2: Day 19, ADR 0013; v3: 1.0.1, ADR 0014)

v3 differs from v1 only in the segment header (§3). The reader accepts all three; `VecDB` writes v3.

Source of truth for `src/storage/wal_writer.cc` (Day 5, B) and `wal_reader.cc` (Day 6, A).
Summarises and pins down ARCHITECTURE.md "WAL on-disk format" + "Reader rule". Changing anything
here is an on-disk format change: A + B approve, bump `version`.

## 1. Files
- One segment per checkpoint interval, named `wal-<first_lsn, 20 digits zero-padded>.log`
  (e.g. `wal-00000000000000000001.log`). Lexical order = LSN order.
- LSNs start at 1, increase by exactly 1 per record, and continue without gaps across segments.
  An LSN is never reused, not even after a torn tail is truncated.
- New segment (including the first WAL of a new DB): write the header → `Sync` → `SyncDir` → only
  then may a record in it be acked.

## 2. Encoding
All integers little-endian, written field by field (never `memcpy` a struct). Floats are IEEE-754
binary32, little-endian, raw bits. **CRC32C** = Castagnoli (reflected poly `0x82F63B78`, init
`0xFFFFFFFF`, final xor `0xFFFFFFFF`); check value: `crc32c("123456789") = 0xE3069283`.

## 3. File header (32 bytes; 28 in v1 and v2)
| Off | Field | Type | Notes |
|---|---|---|---|
| 0 | magic | 8 B | ASCII `VDBWAL01` |
| 8 | version | u16 | `3` (older files: `2`, `1`) |
| 10 | metric | u16 | v2 and v3: `0` L2, `1` inner product, `2` cosine; must equal `Options::metric`, else refuse to open. v1: always `0` and means "not recorded" (v1 defined bytes 8–11 as one u32 version) |
| 12 | dim | u32 | must equal `Options::dim`, else refuse to open |
| 16 | first_lsn | u64 | LSN of the first record in this segment (≥ 1) |
| 24 | schema_crc | u32 | v3 only: CRC32C over the attribute names in schema order, each as `u32 length + bytes`; must match `Options::schema`, else refuse to open |
| 28 (24) | header_crc | u32 | CRC32C of all header bytes before it (offset 24 in v1 and v2) |

## 4. Record = 9-byte header + payload
| Off | Field | Type | Notes |
|---|---|---|---|
| 0 | payload_len | u32 | bytes after this 9-byte header |
| 4 | crc | u32 | CRC32C over `payload_len` (4 B) ‖ `type` (1 B) ‖ payload — i.e. everything except itself |
| 8 | type | u8 | 1 = Insert, 2 = Delete; anything else (with a valid CRC) is invalid |

**Insert payload** (`payload_len = 18 + 4·dim + 6·n_attrs`):
`lsn u64 · id u64 (VecId) · vector dim×f32 · n_attrs u16 · n_attrs × (attr_id u16, value u32)`.
Attrs are sorted by `attr_id`, no duplicates, `n_attrs ≤ kMaxAttrs`.

**Delete payload** (`payload_len = 16`): `lsn u64 · id u64`.

`kMaxAttrs = 16` is a **format constant** (not the schema's count), because `WalReader::Open`
only knows `dim`. `DB::Open` rejects a schema with more than 16 attributes.
`MAX_RECORD_BYTES = 8 + 8 + 4·dim + 2 + 6·kMaxAttrs` (the largest legal payload).

At each record offset the reader classifies what it finds:
- **good**: whole payload present, CRC matches, and the content is valid: known type,
  `payload_len` equals the exact size for that type and `n_attrs`, attrs sorted / unique /
  `≤ kMaxAttrs`, and `lsn == previous_lsn + 1` (first record of a segment: `lsn == first_lsn`).
- **torn**: payload short of EOF, or CRC mismatch. This is what a crash mid-write can produce.
- **invalid**: CRC matches but the content is not valid. A crash can't produce this (the CRC
  says the bytes are what the writer wrote), so it is always **corruption**, even at EOF.

## 5. Reader rule (apply in this order at each record offset)
1. Fewer than 9 bytes left → **torn tail**.
2. `payload_len > MAX_RECORD_BYTES` → **corruption**, unless fewer than `9 + MAX_RECORD_BYTES`
   bytes remain from this header to EOF (then the payload is short of EOF: torn → step 4). Stops one flipped length bit from turning
   995 good records into a "torn tail".
3. Invalid record (§4) → **corruption**.
4. Torn record → **torn tail** only if it is the last thing in the file: the record reaches EOF,
   or every byte after it is zero (file extended but not written). A torn record with any
   non-zero byte after it → **corruption**: refuse to open, report the offset. Never skip or drop
   a record in the middle.

Before accepting a torn tail (rules 1 and 4): (a) the tail's non-zero part (from this offset to
the last non-zero byte) must fit in `9 + MAX_RECORD_BYTES` — a real torn tail is at most one partial
record; trailing zeros (file extended but not written, e.g. a whole page) don't count — else
**corruption**; (b) scan that part for any offset holding a CRC-valid record with an LSN above the
last good one → if found, **corruption**.

A torn tail is allowed **only in the newest segment**; any bad ending in an older segment is
corruption. Accepted torn tail → truncate the file to `valid_bytes` (end of the last good record)
before appending again. Header: the newest segment with fewer bytes than its header (1–27, or 28–31 when the version field says 3), or an all-zero file, means
nothing in it was acked → `valid_bytes = 0`, TornTail (a 0-byte file is `Clean`: nothing to cut); replay deletes that segment and syncs the
dir (the next writer creates a fresh one at `last_lsn + 1`). An all-zero header followed by data
is corruption. A bad
header anywhere else, wrong magic/version, or `dim` mismatch → refuse to open.

`TailState`: `Clean` (ends exactly after a good record, or right after the header when the
segment is empty), `TornTail`, `Corruption`.

Implementation (Day 6): `WalReader::Open` validates the whole segment; corruption makes `Open`
fail with `Status::Corruption` and the offset, so `state()` after a successful Open is `Clean` or
`TornTail`. `ReplayWal` (wal.h) applies the cross-segment rules (order, no LSN gaps, torn tail
only in the newest segment, truncate it).

## Review notes (A, 2026-12-20)
- `kMaxAttrs` made a format constant: the frozen `WalReader::Open(Env*, path, dim)` has no schema.
- CRC-valid-but-invalid records are corruption, not torn: only short / bad-CRC can come from a crash.

## 6. Durability by SyncPolicy
`EveryRecord`: ack ⇒ durable. `EveryN` / `None`: ack ⇒ applied, maybe not durable (≤ N−1 acked
records may vanish on power loss, never on `kill -9`). Any `Append`/`Sync` error poisons the DB
until reopen; a failed fsync is never retried (fsyncgate).

## 7. Worked example (dim = 128)
v1 header, first_lsn = 1 (v2 with cosine has `02 00 02 00` at offset 8 and another CRC):
`56 44 42 57 41 4c 30 31 | 01 00 00 00 | 80 00 00 00 | 01 00 00 00 00 00 00 00 | 43 1f 40 23`
(header_crc = 0x23401F43).
Delete record, lsn = 7, id = 42 (25 bytes; crc = 0xA98B51EA):
`10 00 00 00 | ea 51 8b a9 | 02 | 07 00 00 00 00 00 00 00 | 2a 00 00 00 00 00 00 00`
The Day 5 unit tests must reproduce these bytes exactly.
