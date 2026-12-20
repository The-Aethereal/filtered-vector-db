# 0009 — VecDB: pimpl with one mutex in v0, shared_mutex planned

Date: 2026-12-20 · Status: accepted (shared_mutex planned for Day 13)

**Decision.** `VecDB` hides its state behind a pimpl. One `std::mutex` serializes Insert, Remove and Search.
Writes are WAL-then-apply. Day 13 replaces it with a `std::shared_mutex` (readers share, writers exclusive).
`kWalSyncEveryN = 32` is a compile-time constant; `Options` has no N.

**Why.** The pimpl keeps the public header stable while the internals change. A single mutex is obviously
correct and enough to get recovery and strategies right first. A fixed N keeps `Options` small until a
benchmark shows a need.

**Consequence.** Searches are serialized until Day 13. With `EveryN`, up to 31 acked records can vanish on
power loss (never on `kill -9`). Making N configurable later is an additive `Options` change.
