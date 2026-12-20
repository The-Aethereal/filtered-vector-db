# 0005 — Metrics: cosine stores raw vectors and uses a cosine kernel

Date: 2026-12-20 · Status: accepted (A to confirm in review)

**Decision.** `Options::metric` picks the DistFn through `dist_for(metric, simd)`: L2 -> `l2_sq`,
InnerProduct -> `neg_dot`, Cosine -> `cosine_dist`. Cosine stores the vector exactly as given
(no normalisation at insert) and ranks with `cosine_dist` (1 - cos; 1.0 if either vector is all zeros).

**Returned distances (smaller is closer).** L2 = squared L2 (not sqrt); InnerProduct = -dot;
Cosine = 1 - cos, in [0, 2].

**Why raw, not normalised + neg_dot.** The WAL and snapshots then hold the user's vector under every
metric, so replay, snapshot load and Compact never depend on a normalisation step, and a zero vector
needs no special case at insert. The cost is two extra multiply-adds per dimension until the SIMD
cosine kernel lands; if that is too slow, normalising at the API boundary is a local change
(normalise in Insert/Search before the WAL append, keep neg_dot) but would make the WAL store the
normalised vector, so decide before the format is frozen.

**Persistence.** The snapshot db-meta section already stores the metric; load rejects a mismatch.
A WAL-only directory has no metric record, so reopening it with another metric is not detected.
