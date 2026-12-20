# 0005 — WAL format v1

Date: 2026-12-20 · Status: accepted

**Decision.** Format as in docs/wal_format.md: 28-byte header, then records (9-byte header, CRC32C, payload),
little-endian field by field. `kMaxAttrs = 16` is a format constant, not the schema's attribute count.
A record whose CRC is valid but whose content is invalid is corruption, never a torn tail. Trailing zero
bytes do not count toward the torn-tail size limit.

**Why.** `WalReader::Open` only knows `dim`, not the schema, so it needs a fixed bound for the largest legal
record. A crash can only produce short or bad-CRC records, so a CRC-valid bad record means the bytes were
changed after writing. A file extended but not written (zero pages) is not a partial record.

**Consequence.** Opening a DB with more than 16 attributes is refused. Changing any field is a format change
needing A + B approval and a `version` bump.
