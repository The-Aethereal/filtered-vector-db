# 0017: A batch insert shares one fsync and is not atomic

**Decision (2026-12-28, 1.1).** `InsertBatch` checks all items, appends one ordinary Insert record per item, syncs once and
then applies them. `db.h` states what is durable. A crash in the middle leaves a prefix of the batch.

**Why.** One fsync per insert is the slowest part of a durable load. The log format and recovery stay as they are.

**Alternative.** An atomic batch needs a new record type or a commit record, a format version, and a reader rule for
"complete records of an incomplete batch". Callers can already repeat a batch safely: ids that exist are reported.
