# How-to: HNSW

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

**Approach.** Implement in this order: search_layer on a fixed graph → insert with simple
selection → heuristic selection. Use flat arrays, not vector<vector<>> : level 0 is one
uint32_t array with stride 1 + M0 (count, then ids), and vectors live in one 64-bytealigned float array. Level = floor(−ln(u) × mL) with mL = 1/ln(M), where x =
SplitMix64(seed XOR node_id) and u = ((x >> 11) + 1) * 0x1p-53 , so u is in (0, 1] and



never 0. The hash is stateless, not a running PRNG, so a node draws the same level
whether it was built live, replayed from the WAL, or replayed on top of a snapshot.
Optionally cap the level (e.g. 16).

**Pitfalls (in order of how often they bite).**
1. The neighbor-selection heuristic (Alg. 4) is not optional. Simple top-M selection loses
several recall points on clustered data and hurts filtered search even more, because
the heuristic keeps “long” edges between clusters.
2. Forgetting to shrink the neighbor’s list after adding the back-link, or shrinking it with
simple selection instead of the heuristic.
3. Wrong stop condition: stop when the closest unexpanded candidate is farther than
the worst of the ef results.
4. Entry point and max_level not updated when a new node draws a higher level. Related:
unused slots in the fixed-stride level-0 array left as garbage. Zero them on allocation
and on every shrink, or the byte-identical recovery test fails. Break distance ties by
NodeId in every heap and in neighbor selection.
5. std::unordered_set for visited: 3–5× slower than an epoch-stamped uint32_t
array that you never clear (increment the epoch per query; reset on wrap-around).
6. Shared visited state between threads (shows up on Day 13 under TSan). Keep the pool
inside the index. If you use a thread_local array instead, check its size against the
current index at the start of every search: Compact() and the tests create indexes of
different sizes in one process.

**Test.** Recall vs brute force on 10k (unit test, seconds) and 1M (benchmark). Graph stats:
level-0 mean degree between M and M0, and within a few % of hnswlib’s at the same
parameters; record it as d̄, because the percolation analysis uses it. Level histogram
~geometric. Compare with hnswlib at identical parameters; a recall gap > 0.02 means a
bug, not a design difference.
