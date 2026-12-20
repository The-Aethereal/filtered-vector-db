# 0006 — WAL segments: whole-segment validation, new segment per Open

Date: 2026-12-20 · Status: accepted

**Decision.** `WalReader::Open` reads and validates the whole segment up front; corruption fails `Open` with
the offset, so a successful Open means `Clean` or `TornTail`. Segments are held in memory. Each `DB::Open`
starts a new segment and never appends to an old one. A torn tail is accepted only in the newest segment and is
truncated before appending.

**Why.** Validating first keeps the replay loop simple and lets recovery refuse a damaged log before applying
anything. Checkpoints bound segment size, so memory stays small. A new segment per Open avoids appending
after a truncated or doubtful tail.

**Consequence.** Many Opens leave many small segments until retention (ADR 0008) removes them. A very large
segment (long gap between checkpoints) costs memory at recovery.
