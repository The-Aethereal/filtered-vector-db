# 0014: WAL header v3 records the attribute names

**Decision (2026-12-26, 1.0.1).** The WAL segment header gains a u32 `schema_crc` (CRC32C of the attribute
names in order) before the header CRC: version 3, 32 bytes. `VecDB::Open` returns `InvalidArgument` if the
names or their order differ, before it applies a record or changes a file. For snapshots, which already
store the names, `Open` now compares the names and not only their number.

**Why.** Attributes are stored by position. A database written as `{category, year}` and reopened as
`{year, category}` opened without an error, and every filter read the wrong column.

**Compatibility.** Versions 1 and 2 still open; they are accepted as "names not recorded". Binaries before
1.0.1 refuse version 3 ("unsupported version" or "bad header crc") instead of misreading it. The record
format does not change; records start at offset 32 instead of 28.

**Alternative.** Storing the names themselves gives a better error message but makes the header variable
in size. The snapshot holds the names for anyone who needs to look them up.
