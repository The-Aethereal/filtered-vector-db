# 0016: Checkpoint and compaction run next to searches

**Decision (2026-12-28, 1.1).** `Checkpoint()` and `Compact()` hold `writer_mutex` only. All state lives in one struct;
compaction builds a second one, commits its snapshot, and takes the state lock just to exchange the two.
Writes wait for both; searches do not. `Options::checkpoint_every` (default 10,000 writes, and a quarter of the
vector count) starts a checkpoint inside the write that makes it due. `compact_at` does the same for compactions and is off by
default.

**Why it is safe.** Only the holder of `writer_mutex` changes the state, so it can read it without the state lock while
searches read it too. The snapshot is still the commit point, now before the swap: if writing it fails, nothing in memory
has changed and there is nothing to undo.

**Alternatives.** *Copy the state, then write it:* twice the memory for every checkpoint. *A background thread:* it
would need the same lock, plus shutdown, error and ordering rules of its own; writes would still wait. *Writes during a
compaction:* needs a second log of changes to replay into the new index. Worth it only with much larger databases.

**Consequence.** Compaction still needs memory for two indexes. One insert in 10,000 is slow. A failed automatic checkpoint
does not fail the write that triggered it; `stats().maintenance` says why, and it is tried again later.
