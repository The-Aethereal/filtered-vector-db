# Day 3

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 3 · A — HNSW layout, stateless levels and search_layer

**Learn.** HNSW finds nearby vectors quickly without checking all of them. Picture every
vector as a point on a map, joined by roads to a few close neighbors. To find what’s near a
query, start somewhere, look at your neighbors, move to whichever is closer to the target,
and repeat until nothing nearby is closer. This is a greedy walk.
HNSW adds express lanes: a few upper layers with fewer points and longer roads, like
highways. You cross the map quickly up there, then drop to the detailed bottom layer.
Each point’s top layer is picked at random, and most points live only at the bottom. Here
the level comes from a hash of the node’s id rather than a running random-number stream,
so a node gets the same level however it was added (live, from the log or from a
snapshot).
Today: Algorithms 1, 2 and 5 of the paper. These cover the search inside one layer
( search_layer ). It keeps two lists: candidates still to explore (closest first) and the best
results so far (only the best ef are kept). Stop when the closest unexplored candidate is
already worse than your worst kept result. Don’t open hnswlib’s code until your own
version works. Read: Malkov & Yashunin, arXiv:1603.09320.

**Build.** Flat level-0 array (stride 1 + M0, zero-filled on allocation), per-node upper lists,
stateless level function (SplitMix64 of seed ^ node , mapped to u in (0, 1]), visited pool
owned by the index, search_layer with candidate min-heap + result max-heap; ties
broken by (dist, NodeId) everywhere.

**Tasks.**
Set up the memory layout: level 0 is one flat uint32_t array, 1 + M0 slots per node
(count, then neighbor ids), zero-filled on allocation; upper levels: a neighbor list per
node; vectors: one 64-byte-aligned float array
Level function: floor(−ln(u) × mL) with mL = 1/ln(M), x = SplitMix64(seed ^ node), u =
((x >> 11) + 1) * 0x1p-53 , so u is in (0, 1]; u = 0 would give ln(0) = −∞
Visited pool owned by the index: an epoch-stamped uint32_t array, not
std::unordered_set (3–5× slower)



search_layer with a candidate min-heap and a result max-heap; stop rule: the

closest unexpanded candidate is farther than the worst of the ef results; break ties by
(dist, NodeId) in every heap
Tests: hand-built 2-D grid graph → search_layer returns the exact neighbors;
level(node) is identical across runs and doesn’t depend on insert order; the level
histogram drops by about 1/M per level

**Done when.** search_layer on a hand-built 2-D grid graph returns exact neighbors;
level(node) is identical across runs and independent of insert history; level histogram
decays by ~1/M; no node ever gets an infinite or huge level.

## Day 3 · B — MetadataStore, Roaring bitmaps and the filter AST

**Learn.** Bitmaps. A bitmap is a long row of yes/no bits, one per vector. Bit 5 is 1 if vector 5
has, say, “category = shoes”. Combining filters becomes simple bit logic: AND for “shoes
and red”, OR for “shoes or boots”. Computers do this extremely fast.
Roaring bitmaps. Plain bitmaps waste space when only a few bits are set. Roaring splits
the ids into chunks of 65,536 and stores each chunk in whichever form is smallest: a short
sorted list (few items), a plain bitmap (many items), or runs such as “1000–2000” (long
stretches). You get both speed and small size. Counting the 1s ( cardinality() ) is exact
and instant, and later it gives you exact selectivity for free.
Two views of the same metadata. A column per attribute answers “what is vector 42’s
category?”. A bitmap per (attribute, value) answers “which vectors are shoes?”.
A filter AST is the filter written as a small tree, for example And(Eq(category, 3),
Range(day, 10, 20)), which you evaluate into one bitmap. Read: Lemire et al., “Better
bitmap performance with Roaring bitmaps” (2016); CRoaring README (C++ API).

**Build.** Schema , MetadataStore (columns + inverted bitmaps in sorted std::map s), filter
AST, eval() .

**Tasks.**
Define Schema (which attributes exist)
Build MetadataStore : columns (one vector<uint32_t> per attribute, indexed by
NodeId); inverted bitmaps (a sorted std::map<value, Roaring> per attribute;
sorted keeps serialization deterministic)
Filter AST: Eq, In, Range, And, Or, Not, with shared_ptr<const ...> nodes so
expressions are cheap to copy



eval() : turn an expression into one bitmap; a day range is an OR of day bitmaps

( Roaring::fastunion ); Not is taken against the live set, not all ids
Differential test: 200 random predicates on 1M rows; bitmap result == naive column
scan
Google Benchmark: 10%-selective Eq < 1 ms; In over 100 cluster_id values < 2 ms

**Done when.** 200 random predicates (Eq/In/Range/And/Or/Not) on 1M rows: bitmap ==
naive column scan; a 10%-selective Eq evaluates in < 1 ms; an In over 100 cluster_id values
in < 2 ms (Google Benchmark).
