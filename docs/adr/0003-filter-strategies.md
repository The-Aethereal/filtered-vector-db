# 0003 — Exact selectivity from Roaring bitmaps; four strategies with a budget and a Pre fallback

Date: 2026-12-20 · Status: accepted

**Decision.** The filter is evaluated to a Roaring bitmap `S` first, so selectivity `s = |S| / n` is exact, not
estimated. Four strategies sit behind one `search_filtered` signature: Pre (exact scan of `S`), Post
(`ef' = min(2048, max(ef, alpha*k/s))`), TraverseStrict and TraversePermissive. Permissive stops after a
distance-computation budget (default `2 * |S|`). If Post / Strict / Permissive return fewer than
`min(k, |S|)` results, the search falls back to Pre and sets `fallback` in the stats.

**Why.** Bitmaps are cheap to build and give the planner a true `s`. No single strategy wins across
selectivities, and a budget plus fallback bounds the worst case and guarantees a full answer.

**Consequence.** Every query pays for bitmap evaluation. `Auto` is resolved by the planner to one of the four;
inside `search_filtered`, `Auto` is treated as Pre. The fallback rate is a stat to watch in benchmarks.
