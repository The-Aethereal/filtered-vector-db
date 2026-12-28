# 0018: Strict traversal needs matches to be denser near the query

**Decision (2026-12-28, 1.1).** The planner chooses strict traversal only if the share of matches in the query's
neighbourhood is at least twice the global share. For 15 % to 30 % it weighs post-filtering against a scan by estimated cost.

**Why.** v2 was calibrated on SIFT. On overlapping clusters it chose strict whenever 4 of 25 neighbours passed, although
matches were no denser there than elsewhere. The filtered graph then falls apart into islands and recall dropped to 0.6 while the
exact scan cost the same. Post-filtering cannot fail that way: what it returns are the nearest vectors it saw, filtered.

**Evidence.** `results/v1.1/README.md`. The ratio was chosen on one set of queries and judged on another.

**Rejected.** Raising `ef` for post-filtering by 1/s keeps recall constant, but halves the speed at 50 % on SIFT, where recall is
already 0.993. Callers who want more recall can now pass `ef`.
