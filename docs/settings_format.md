# Settings file (`vecdb.meta`)

What a database was created with. Written once, when it is created or when a database from 1.0.1 or
older is opened, and never changed afterwards. Code: `src/db/settings.cc`. All integers are
little-endian.

| Field | Type | Notes |
|---|---|---|
| magic | u32 | `0x4D434456`, the bytes `VDCM` |
| version | u32 | `2` |
| dim | u32 | |
| metric | u32 | 0 L2, 1 inner product, 2 cosine |
| M, M0, ef_construction | 3 x u32 | |
| seed | u64 | |
| n_attrs | u32 | at most 16 |
| names | n_attrs x (u32 length + bytes) | |
| crc32c | u32 | over everything before it; version 2 only |

**Writing.** `vecdb.meta.tmp`, `Sync`, `Rename`, `SyncDir`, all before the first WAL segment is
created. A database therefore never holds a record without its settings, and a crash before that
point leaves an empty directory.

**Version 1** was written by the 1.0.x command line tool, without the checksum. The engine reads it
and leaves it alone. Its metric 2 has another meaning: the tool normalised the vectors and stored them under
the inner-product metric. For such a database `Settings::normalized` is true, the engine normalises
vectors and queries itself, and distances stay `-cos` as that tool printed them.

**No file.** `Open` takes the settings from the newest readable snapshot. If there is only a log, the
caller must give them once; the WAL header confirms dim, metric and attribute names, but cannot confirm M.

**Damaged file.** `Open` returns `Corruption`. Moving the file away makes the settings come from the
snapshot again (not for version 1 with cosine, where the snapshot says inner product).
