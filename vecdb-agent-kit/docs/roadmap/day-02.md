# Day 2

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 2 · A — Brute force, recall@k and the benchmark CLI

**Learn.** Sanitizers are compiler options that add safety checks while your program runs.
AddressSanitizer (ASan) catches memory bugs, such as reading past the end of an array
or using memory after it was freed. It stops at the faulty line with a report, instead of the
program crashing somewhere random later. UndefinedBehaviorSanitizer (UBSan) catches
things like integer overflow. You turn them on with -fsanitize=address,undefined ; the
asan preset already does this. Programs run about 2× slower, so use them for tests, not
benchmarks. When reading a report, the first stack line in your code is usually the bug.
recall@k is the main quality score. Of the true 10 nearest neighbors, how many did the
search find? Finding 9 of 10 gives 0.9. If fewer than k vectors pass a filter, divide by that
smaller number. Brute force (compare against every vector) always scores 1.0, which is
why it is the reference everything else is checked against.
Read: Clang AddressSanitizer and UBSan docs; google/sanitizers wiki.

**Build.** BruteForce (heap top-k); recall evaluator; bench_filtered CLI skeleton that
writes results JSON (commit, host, CPU, flags, params, per-point recall/QPS/DC).

**Tasks.**
Implement BruteForce : distance to every vector; keep the best k in a heap



Write the recall evaluator: recall@k = |found ∩ truth| / min(k, |S|); match ties by
distance, not only by id (SIFT has many equal distances)
Skeleton of the bench_filtered CLI that writes a results JSON: run info (git commit,
host, CPU, compiler flags, parameters); per point: recall, QPS, distance computations
(DCs)
Check against the official sift_groundtruth.ivecs on 1,000 queries (≥ 99.9%
match)
Run the test suite with the asan preset

**Done when.** Brute force on 1,000 SIFT queries matches sift_groundtruth.ivecs top-10
at ≥ 99.9% (ties allowed); asan preset passes.

## Day 2 · B — GPU ground truth, k-means and synthetic metadata

**Learn.** Every search will be scored against exact answers (“ground truth”). Computing
them is just a huge amount of arithmetic, which is what the A100 is good at.
uv is a fast Python package and environment manager ( uv venv , uv pip install torch
numpy ).
PyTorch on the GPU. Load a chunk of queries and all base vectors onto the GPU. Compute
every query-to-vector distance in one big matrix operation, then torch.topk picks the 10
smallest per query. To apply a filter, set the distance of every vector that fails it to infinity
first, so it can never be picked. Work in chunks of about 1,000 queries so it fits in memory.
k-means groups vectors into k clusters, each around a center point. You’ll use the clusters
to build filters that select vectors near a query (correlated) or far from it (anti-correlated).
AI tools can write most of this boilerplate. Your job is to check that the output is right.
Read: PyTorch docs ( torch.cdist , torch.topk ); uv docs.

**Build.** ground_truth_gpu.py ; kmeans_gpu.py (k = 1,000 → cluster_id per base vector +
each query’s clusters ranked by centroid distance); gen_attrs.py : sel, category (Zipf, 100
values), day (365 buckets); GT for 3 regimes × 5 selectivities on SIFT100k and SIFT1M; GT
for GIST100k.

**Tasks.**
Set up a Python env with uv (numpy, torch); on a GPU node, check
torch.cuda.is_available() is True



ground_truth_gpu.py : exact top-10 for every query; chunks of ~1,000 queries;

compute each distance matrix once and apply all filter masks to it; save results as
.ivecs ; check it reproduces the official SIFT GT for all 10k queries
SIFT is exact in float32 (integer values, sums below 2²⁴); for GIST (real-valued) store
the distances too and match ties within a 1e-5 relative tolerance
kmeans_gpu.py with k = 1,000: cluster_id for every base vector; for each query, the

clusters ranked by distance to their centers
gen_attrs.py : synthetic metadata — sel (0–999, for exact selectivities), category

(Zipf, 100 values), day (365 buckets)
Generate GT for 3 regimes × 5 selectivities on SIFT100k and SIFT1M, plus GIST100k. If
the day runs long, the cluster-regime GT can wait until Day 7 (first needed Day 9)
Document every file format in docs/data.md

**Done when.** GPU GT reproduces the official SIFT GT for all 10k queries; formats in
docs/data.md . If the day runs long, the cluster-regime GT may slip to Day 7: it is first
needed on Day 9.

## Day 2 · ↔ — Freeze interfaces and Gate 0

**Learn.** Freezing interfaces means agreeing on the outside of each module (function
names, inputs, outputs) before writing the inside. Once the headers are merged, each of
you can write code against the other’s module even though it doesn’t work yet. It is a stub:
it compiles, and its tests fail until it is implemented.
Gate 0 is the first proof that your measuring stick is right. Two independent ways of
computing the exact answer, C++ on the CPU and Python on the GPU, must agree.

**Build.** Interfaces frozen: stub headers merged for hnsw.h , filter.h ,
metadata_store.h , env.h , wal.h , snapshot.h , db.h (with Metric in Options ), with
stub implementations that compile and fail tests. Gate 0: A’s C++ brute force on 100
filtered queries vs B’s GPU GT.

**Tasks.**
Write and merge stub headers ( hnsw.h , filter.h , metadata_store.h , env.h ,
wal.h , snapshot.h , db.h ); each one compiles, has stub bodies and has tests that
fail for now
Run Gate 0: A’s C++ brute force on 100 filtered queries vs B’s GPU ground truth; must
match exactly by distance
If Gate 0 fails, fix it before any HNSW work starts




**Done when.** Both of you can build against the other’s interfaces from Day 3; Gate 0
matches exactly by distance.
