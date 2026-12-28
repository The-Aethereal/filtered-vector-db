# 0015: The engine stores its settings in vecdb.meta

**Decision (2026-12-28, 1.1).** `VecDB::Open` writes dim, metric, index settings and attribute names to
`vecdb.meta` when it creates a database ([format](../settings_format.md)). Later opens use the stored
values. `Options::dim = 0` means "take everything from the directory". A different dim, metric or
schema is an error; a different `hnsw` is ignored, because it can only matter at creation.

**Why.** The CLI, `paper_search` and Python each had their own idea of the settings. A CLI cosine database gave
wrong scores in Python, Python databases did not open in the CLI, and a log replayed with another `M`
built another graph without a word.

**Alternatives.** *Extend the WAL header:* variable size, repeated in every segment, and retention deletes
old segments. *Use only the snapshot:* a new database has none. *Refuse a different `hnsw`:* `Options` cannot tell
a default from a choice, and code that passes the default for an `M = 48` database works today.

**Compatibility.** The name and the first fields are those of the CLI's old file, so both versions share one
reader. CLI cosine databases from 1.0.x are served as they were written (normalised, `-cos`) rather than
converted: their results stay bit-identical, at the price of one `normalized` flag. The 1.0.1 CLI refuses a
version 2 file; 1.0.1 Python and C++ ignore it.
