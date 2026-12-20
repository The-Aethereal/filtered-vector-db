# How-to: Filter strategies and why traversal disconnects

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

**Approach.** All four share a signature and fill SearchStats .



• Pre-filter: iterate the bitmap, compute exact distances, keep a top-k heap. Cost = |S|
distance computations. Exact.

• Post-filter: unfiltered search with ef’ = min(cap, max(ef, α·k/s)), then drop nonpassing results. With the cap fixed (2,048), recall collapses at low s. Plot that.

• Strict traversal: in search_layer , skip any neighbor that doesn’t pass. Upper layers
still route through all nodes (otherwise you may never reach the passing region); only
level 0 is filtered. Strict always seeds from the level-0 entry, expanding it even when it
fails the filter but never returning it, so the strict curve measures connectivity rather
than a seeding artifact. Say so in the README.

• Permissive traversal: expand every neighbor, but only insert passing nodes into the
result heap. The stop condition needs care: compare against the worst passing result.
It also needs a budget. If fewer than ef passing nodes are reachable (0.1% of SIFT100k
is 100 vectors, fewer than ef = 128), the result heap never fills, the stop rule never
fires, and the search walks the whole graph. Stop at max_dist_comps (start at 2 × |S|,
the point where pre-filter is clearly cheaper), set budget_hit , and let the planner fall
back to pre-filter. Mark budget-hit points in the sweeps rather than hiding them.
Why strict traversal breaks. Each node keeps about d̄ × s passing neighbors, where d̄ is
the measured mean level-0 degree (below M0 = 32, because Alg. 4 prunes). When that
expected degree drops below ~1, near s ≈ 1/d̄, the passing-induced subgraph falls apart
into many small components, like a random graph below its percolation threshold. Treat
1/d̄ as an order-of-magnitude guide, not a law: HNSW graphs aren’t random graphs.
Greedy search gets stuck in whichever component it lands in. With correlated filters it
breaks later; with anti-correlated filters, earlier. graph_diag --components (union-find
over the passing-induced level-0 graph) shows the weakly connected components;
directed reachability (BFS along out-edges from the level-0 entry) predicts strict recall
more closely, because search follows out-edges only. Put both plots in the README next
to the recall plot. ACORN’s fix is to look at neighbors-of-neighbors when a node’s passing
degree is low, which raises the effective degree from about d̄ × s towards d̄² × s.

**Test.** At s = 100%, all four must equal unfiltered search. Pre-filter recall must be exactly 1.0
everywhere. Every strategy returns min(k, |S|) results: a filter with 7 matches returns 7,
which is not a failure and must not trigger the fallback.
