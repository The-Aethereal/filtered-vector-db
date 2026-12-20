# 0002 — HNSW as the index, with stateless levels and a flat level-0 array

Date: 2026-12-20 · Status: accepted

**Decision.** The ANN index is HNSW (not IVF). A node's level is a pure function of `(seed, node id)`
(splitmix64 hash, `floor(-ln(u) * mL)`, capped at `kMaxLevel = 16`); no RNG state is kept. Level 0 is one flat
`n × (1 + M0)` `uint32` array (count, then ids). Neighbours are chosen with the heuristic (Alg. 4) both when
connecting a new node and when shrinking an over-full back-linked list.

**Why.** HNSW gives better recall per distance computation than IVF at our sizes and stays usable under
filters, which traversal strategies need. Hash-derived levels make live builds, WAL replay and
snapshot + WAL replay give every node the same level (replay-safe). The flat array is cache friendly and
trivially snapshot-able. The heuristic keeps long edges and avoids clustered neighbour lists; "closest M" in
shrink would undo that.

**Consequence.** Levels cannot be re-rolled; changing the hash or `M` is an index-format change. Recall
and graph stats are checked against hnswlib (ADR 0011).
