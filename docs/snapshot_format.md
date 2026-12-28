# Snapshot file format (`snap-<last_lsn:020>.bin`)

Version 1. All integers little-endian, written field by field. Implemented in
`src/storage/snapshot.cc`; section ids in `src/storage/section_ids.h`. This refines the table in
ARCHITECTURE.md: the storage layer only knows numbered, checksummed sections, so the per-component
layouts below are owned by `HnswIndex::save` and `MetadataStore::save`.

```
header (24 B)   magic "VDBSNAP1" | version u32 = 1 | section_count u32 | last_lsn u64
table           section_count x { id u32 | crc32c u32 | offset u64 | size u64 }
table_crc u32   crc32c over header + table (all bytes before it)
sections        raw bytes, back to back, ascending id, no padding; first offset = header+table+4
```

* Everything is CRC'd: the header and table by `table_crc`, each section by its own `crc32c`.
* `open` checks magic, version, table CRC, ascending ids, contiguity and that the last section ends
  exactly at the end of the file. `read(id, dst)` streams the section straight into `dst` and
  checks its CRC (Corruption on mismatch).
* Write path: `snap.tmp` -> Sync -> Close -> Rename -> SyncDir. `add` copies the bytes.
* Read path: one open `SequentialFile`, sections read in ascending id order (the gap is skipped
  through a 64 KiB scratch buffer); reading an earlier section again reopens the file.

## Sections (arrays are bulk-copied; a static_assert requires a little-endian host)

| id | contents |
|---|---|
| 100 | HNSW meta: dim u32, M u32, M0 u32, efC u32, seed u64, n u64, entry u32, max_level i32 (-1 = empty) |
| 101 | levels: n x u8 |
| 102 | level 0: n x (count u32 + M0 x u32), unused slots zero |
| 103 | upper offsets: (n+1) x u64, in u32 units; node i owns level(i) x (1+M) u32 |
| 104 | upper lists, flattened (count u32 + M x u32 per level) |
| 105 | vectors: n x dim x f32 |
| 200 | metadata schema: u32 attr count, then per attr u32 len + name bytes |
| 201 | columns: per attr u64 len + len x u32 |
| 202 | inverted: per attr u32 value_count, then per value (ascending) u32 value, u32 nbytes, Roaring portable bytes |
| 300 | db meta: dim u32, metric u32, n_attrs u32, last_lsn u64, n_nodes u64 |
| 301 | id map: n_nodes x u64, NodeId -> VecId, live or deleted |
| 302 | live NodeIds, Roaring portable bytes |

Sections 100, 200 and 300 also give `Open` the settings of a database that has no `vecdb.meta`
([settings_format.md](settings_format.md)).

Output is deterministic: arrays are written as they are in memory, unused slots are zero, maps are
iterated in key order, there are no timestamps.
