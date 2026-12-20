# How-to: Benchmark data and ground truth

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

**Approach.** SIFT has no metadata, so you design it. To hit exact selectivities, give every
vector a sel value in [0, 1000) and filter with sel < t (t = 1, 10, 100, 500, 1000 → 0.1%, 1%,
10%, 50%, 100%). That gives the independent regime. All three regimes use the same 10k
queries at every point:



• Independent: sel is a random permutation of ranks; the filter is sel < t , the same for
every query.

• Correlated: k-means (k = 1,000) on the A100 gives every base vector a cluster_id .
For query q, the filter is cluster_id IN (q's nearest clusters by centroid
distance) , adding clusters in order until their total size reaches s · N. Selectivity is
then approximate (clusters differ in size), so record the actual |S| per query and plot
the mean.

• Anti-correlated: the same construction with q’s farthest clusters.
At 0.1% the cluster regimes pick about one cluster, so every query stays valid at every
selectivity. These filters also exercise the In + fastunion path; at 50% that is a union of
~500 bitmaps per query, so time filter evaluation separately from search.
Exact filtered ground truth: per (regime, selectivity), and per query for the cluster
regimes, mask distances of non-passing vectors to +∞ and take topk(10) . 10k queries ×
1M × 128 is ~2.6 TFLOP. Compute each chunk’s distance matrix once (~1,000 queries per
chunk) and apply all 15 masks to it, so the whole job takes seconds on an A100.
VectorForge sizes: the unfiltered scaling runs use prefixes of SIFT1M (first 1k, 10k, 100k
base vectors) plus the full 1M, with ground truth recomputed per prefix on the GPU.

**Pitfalls.** Ties at equal distance make “exact match” tests flaky, so compare distances, not
just ids. SIFT is stored as float in .fvecs but integer-valued, with every sum below 2²⁴, so
SIFT ground truth is exact in float32 and ties are common. GIST is real-valued: matmulbased GPU distances can differ from C++ distances in the last bits, so for GIST100k store
distances with the ground truth and match ties within a 1e-5 relative tolerance. Seed
every random choice and save the seeds in the JSON. Use 100 queries for smoke tests,
1,000 for development sweeps, and all 10k only for final runs. Report the per-query
selectivity distribution of the cluster regimes, not just its mean.

**Test.** Gate 0: C++ brute force == GPU GT on sampled queries.
