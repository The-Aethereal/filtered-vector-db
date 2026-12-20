# How-to: Metadata and bitmaps

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

**Approach.** Two views of the same data: a column per attribute ( vector<uint32_t> ,
indexed by NodeId) for row lookups, and a map<value, Roaring> per attribute for set
algebra. Time = a day attribute; a range becomes the OR of day bitmaps (use
Roaring::fastunion ). For the arXiv application, year and category are ordinary
attributes.




**Pitfalls.** Roaring::contains() is a binary search plus a container lookup: fine for postfilter, slow inside graph traversal, which calls it millions of times. For traversal, materialize
the result once per query into a plain bitset (1M bits = 125 KB) and test bits. Do it lazily,
only when the planner picks a traversal strategy. Pre-filter iterates the Roaring bitmap
directly, and at 0.1% a 125 KB fill is wasted work (a few microseconds, measurable next to
a ~30 µs scan). Benchmark both; it’s a good micro-lesson. Cluster filters have a cheaper
form still: a 1,000-entry allowed-cluster mask checked against the cluster_id column, with
no bitmap union at all. Post-filter and both traversals use that form; pre-filter iterates the
selected clusters’ bitmaps one after another. Give every strategy its cheapest predicate
and report end-to-end time (filter + search), with the filter share shown separately. Not
must be evaluated against the live set, not against [0, 2³²).

**Test.** Randomized differential test against a naive scan (Day 3 Done-when).

## Edge-case semantics and `cardinality()`

- Absent is not 0: a row/attribute that was never `put()` reads as 0 from `get()` (column padding) but is in no inverted bitmap, so `Eq{a,0}` matches only rows explicitly stored with 0. `Not(...)` is relative to the live set, so absent rows are included in `Not(Eq{a,v})`.
- `Range` with `lo > hi` is empty; bounds are inclusive (0 and UINT32_MAX are valid). `In{}`/`Or{}` are empty, `And{}` is `live`. Unknown attribute ids evaluate to empty (and `put()` ignores them).
- `MetadataStore::cardinality(expr, live)` equals `eval(expr, live).cardinality()` but does not build a bitmap for True/Eq/In/Range/Not (uses `and_cardinality`; a node has one value per attribute, so per-value bitmaps of an attribute are disjoint and counts add). `And`/`Or` with 2+ kids fall back to `eval`. Use it for selectivity estimates in the planner.
