# How-to: Selectivity estimator and planner

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

**Approach.** Because every filter is evaluated to a Roaring bitmap anyway, selectivity is
exact and nearly free ( cardinality() ). The hard part is the cost model, not the estimate:



1. From the Day 13 sweeps, record measured end-to-end latency, recall and DCs for each
(strategy, selectivity bucket, ef), on one half of the queries.
2. Planner v1 is a lookup table: per selectivity bucket, the configuration with the lowest
measured latency that meets the recall target, interpolated in log-selectivity between
buckets. Don’t convert DCs to time with one ns-per-DC constant: bitmap work, heap
operations and cache misses differ by strategy, so measured time is the honest input.
Still fit the DC model (pre ≈ |S|; permissive ≈ c₁ · ef / s^α, by log-log regression) as a
diagnostic, because it explains the table’s shape.
3. For each query: compute |S| (cardinality, or the summed sizes of the selected
clusters), look up the plan, run it. Fallback: budget hit, or fewer than min(k, |S|) results
→ rerun as pre-filter.
v2 for correlation. Global selectivity lies under correlation: 10% may pass globally but 0%
near the query. Probe cheaply: reuse the upper-layer descent that every traversal already
does, then measure the filter pass rate over the level-0 entry’s 1- and 2-hop neighbors (≤
M0 + M0² bit tests, 0 extra distance computations). Use that local selectivity in the
lookup, and always include probe time in reported planner numbers. Probe only in the
ambiguous middle: below the pre-filter cutoff from the table (roughly 1–2% of N), skip the
probe and pre-filter directly. That’s what “selectivity-based planner” should really mean
here.

**Pitfalls.** Fitting on the same queries you evaluate on (split queries 50/50). Comparing
strategies at different recall levels.

**Test.** Day 14/15 Done-when: planner within 85% of best QPS at recall ≥ 0.90 in every
regime.
