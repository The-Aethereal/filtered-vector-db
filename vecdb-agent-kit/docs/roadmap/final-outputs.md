# Final outputs (README, FR table, DESIGN.md, methodology, interview Qs)

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

README structure
1. Title + one-sentence pitch (“A filtered vector database in C++20, built from scratch to
measure when each filtering strategy wins”) + the demo-video link.
2. The chart, right at the top, with a three-sentence reading of it.
3. Quickstart: 4 commands: clone, cmake --preset release , scripts/fetch_sift.sh ,
bench_filtered --dataset sift100k . Plus one CLI example ( vecdb_cli build +
search ).
4. VectorForge requirements: a table mapping FR1–FR10 to source files and tests
(below).
5. Architecture: module diagram + the write path (lock → WAL → fsync → apply → ack)
and the recovery path, linking to DESIGN.md .
6. Durability guarantees, stated precisely: “With SyncPolicy::EveryRecord , every
acknowledged insert/delete survives process crash (verified: 500 random kill -9
runs) and simulated power loss (verified: 1,000 fault-injection runs), with fsync
ordering checked call by call by a recording Env. A bulk build is not durable until its
final checkpoint. Not tested: real power loss, disk firmware lying about flushes,
network file systems.”
7. Benchmark methodology (the list below, condensed) + hardware table + Recall@K
note: VectorForge divides by K; this project divides by min(K, |S|); the two are
identical for unfiltered search.



8. Results and findings: main chart; per-regime small multiples; component-count
(percolation) and directed-reachability plot; SIMD speedup table; thread-scaling plot;
the 1k/10k/100k/1M unfiltered table with speedup over brute force; the SIFT100k
M/efC trade-off plots; the paper-search demo. Include what surprised you.
9. Design decisions linking to docs/adr/ : why HNSW, why exact selectivity from
bitmaps, why a writer mutex plus a global shared_mutex , what was cut and why.
10. Limitations and next steps: concurrent writers, disk-resident index (DiskANN),
neighbor repair, ACORN-style index construction, compaction blocking the DB for its
full rebuild, no quantization.
11. References (HNSW, ACORN, Filtered-DiskANN, Roaring, LevelDB log format, ANNBenchmarks).

VectorForge requirements traceability
Requirement

Where it is implemented

Evidence

FR1: vectors with
unique ids and
configurable dimension

Options::dim , VecDB::Insert ,
VecId

insert/open tests; duplicateid → AlreadyExists test

FR2: cosine, Euclidean
and dot product from
scratch

src/distance/ scalar + AVX2

test_distance.cc

kernels; Metric

accuracy tests for all three

FR3: brute-force
search

index/brute_force.h

brute force vs GPU ground
truth (Gate 0)

FR4: an ANN algorithm
from scratch

index/hnsw.*

recall vs brute force;
hnswlib reference line

FR5: configurable topK

VecDB::Search(k) , CLI --k

CLI search tests for several
K

FR6: bulk insertion and
index construction

vecdb_cli build

SIFT10k build + search,
recall@10 ≥ 0.97; kill-midbuild test

FR7: save and load
indexes from disk

WAL, snapshots, Checkpoint ,

byte-identical snapshot;
crash and power-loss
harnesses

Open



Requirement

Where it is implemented

Evidence

FR8: CLI / API / library

tools/vecdb_cli.cc ,

CLI subcommand tests

include/vecdb/

FR9: ANN vs bruteforce benchmarks

bench/ , scripts/ , results/

1k/10k/100k/1M table,
speedup, trade-off plots

FR10: practical
application

scripts/embed_arxiv.py ,

same query with and
without filters; planner
choice shown

scripts/paper_search.py

Implementation constraint. No FAISS, hnswlib, Annoy, Milvus, ChromaDB or Pinecone in
the engine. hnswlib appears only as an external reference line in the benchmarks. PyTorch
is used only for exact ground truth, k-means and embeddings during data preparation.
The pretrained sentence-transformers model only produces vectors for the application; it
is not an index.

DESIGN.md (top level)
DESIGN.md explains the architecture, algorithms, design decisions, complexity analysis

and limitations. It includes:

• Architecture: the module table and write/read/recovery paths from Section 3; the
lock order.

• Algorithms: HNSW (Alg. 1–5, the heuristic), the four filter strategies, planner v1/v2,
WAL reader rule, snapshot + retention.

• Complexity: brute force O(N·D) per query; HNSW build ≈ O(N log N · efC · D); HNSW
query ≈ O(log N · ef · D) in practice; memory O(N·(D + M0)); filtered-search cost per
strategy in distance computations (pre ≈ |S|; post ≈ ef’; permissive ≈ ef/s up to its
budget); WAL append O(D); recovery O(records since the snapshot).

• Design decisions: links to the ADRs; why no mmap; why a stateless level hash; why
measured latency for the planner.

• Limitations: no neighbor repair, a single writer, compaction blocks the DB for the
whole rebuild, no quantization.

• Tooling note: the implementation constraint above; pretrained embedding models are
explicitly allowed by the VectorForge rules.



Benchmark methodology that makes the chart trustworthy
Fairness rules

• Same build for every strategy: one index (M=16, M0=32, efC=200, seed 42), loaded
from one snapshot.

• Same 10k queries for every point and every regime; queries are never inserted into the
index.

• Compare at equal recall. For each (strategy, selectivity), sweep the knob (ef ∈ {10, 16,
24, 32, 48, 64, 96, 128, 192, 256, 384, 512}; post-filter oversample α ∈ {1, 2, 4, 8} with cap
2,048) and keep the Pareto frontier.

• Fit planner parameters on query half A, evaluate on half B.
• Exact filtered ground truth from the GPU, verified against C++ brute force (Gate 0).
• Recall@10 = |returned ∩ GT| / min(10, |S|), averaged over queries. Ties are matched by
distance, not id.
Measurement rules

• A whole node with no other jobs ( sbatch --exclusive on the partition agreed on
Day 1); a single thread pinned to a core that numactl -H shows on node 0, with
numactl --membind 0 , for the QPS chart; record the chosen core in the results
JSON. Thread scaling is a separate experiment.

• Warm-up pass over all queries before timing; 5 timed repetitions; report median with
min–max error bars. Flag any point with spread > 5%.

• QPS = queries / wall time for the whole batch, measured with
std::chrono::steady_clock ; also record p50/p99 latency per query. Times are end-

to-end (filter evaluation + search), with the filter share reported separately; each
strategy uses its cheapest predicate form.

• Record distance computations per query next to QPS, so readers can see that cost
differences are algorithmic, not noise.

• Every results JSON stores: git commit, dirty flag, compiler + flags, lscpu model, core
count, pinned core, node name, FS type, date, dataset hash, seeds, all parameters.
plot.py reads only JSON; no hand-edited numbers.

• Index build time and memory reported separately from query time.
• VectorForge scaling and trade-off suite: unfiltered runs at N = 1k, 10k, 100k (prefixes
of SIFT1M, 128-d) and 1M, each recording Recall@10, mean and p99 latency, build time,
RSS and index bytes, and speedup = brute-force latency / HNSW latency at recall ≥



0.90 and ≥ 0.95; plus a SIFT100k sweep over M ∈ {8, 16, 32}, efC ∈ {100, 200, 400}, ef
swept (recall vs QPS; memory and build time vs M). The 1M parts run as overnight
sbatch jobs.

• Two reference lines: hnswlib at the same parameters (shows your HNSW is
reasonable) and GPU batched brute force on the A100 (exact recall, very high batch
throughput but a different latency profile; a good discussion point about batch vs
online serving). The chart labels it as batched throughput, not comparable to online
per-query CPU latency.
The headline figure. Two panels sharing the x-axis (selectivity, log scale: 0.1%, 1%, 10%,
50%, 100%). Top: recall@10 for each strategy at its default setting. Bottom: best QPS
achieving recall@10 ≥ 0.90 for each strategy (a missing point = can’t reach 0.90), with the
planner as a thick line. Independent regime in the main figure; correlated and anticorrelated as small multiples below.

Demo video (up to 10 minutes)
Architecture → durability demo ( kill -9 and recover) → filtered-search chart and what
it means → paper-search application (same query with and without filters, planner choice
shown). Public link in the README; it must open without requesting permission.

Resume bullets (fill in your measured numbers)

• Built a filtered vector search engine from scratch in C++20: HNSW index, Roaringbitmap metadata, CRC32C write-ahead log and atomic snapshots; recall@10 of 0.9x at
N QPS/core on SIFT1M, within x% of hnswlib.

• Designed a selectivity-aware query planner that chooses among pre-filter, post-filter
and in-graph filtering using measured costs; stays within x% of the best strategy
from 0.1% to 100% selectivity, avoiding post-filter recall collapse (0.xx → 0.9x at 1%).

• Verified crash safety with a randomized kill -9 and fault-injection harness (500 +
1,000 runs, 0 lost acknowledged writes); hand-written AVX2/FMA distance kernels
gave x× end-to-end query speedup.



Interview questions this prepares you for
Topic

Questions

Index

Why HNSW over IVF or LSH? What are its build and
query complexities? Why does the neighborselection heuristic help? What do M and ef trade
off? Memory per vector? Why derive levels from a
hash instead of a running PRNG?

Filtering

Why does strict filtered traversal fail at low
selectivity? What is percolation here? How does
ACORN fix it? When does pre-filtering win, and
why? What stops permissive traversal from
scanning the whole graph?

Planner

How do you estimate selectivity without exact
bitmaps (histograms, sampling)? Why do estimates
fail under correlation? How did you avoid
overfitting the cost model?

Durability

What does fsync guarantee? Why fsync the
directory? What does kill -9 test that power
loss doesn’t, and vice versa? How do you tell a torn
write from a corrupted length field? Why CRC and
not a cryptographic hash? What happens if you
crash mid-snapshot?

Storage design

Why WAL + snapshot instead of updating in place?
Why is the ack after the fsync? How would group
commit change throughput and latency?

Performance

Why doesn’t the compiler vectorize the scalar
loop? Why 4 accumulators? Why does SIMD help
more on GIST than SIFT? What did perf show?
What is IPC telling you?

Benchmarking

How did you make the comparison fair? How did
you handle noisy shared hardware? Why report
DCs? Why compare at equal recall?



Topic

Questions

Concurrency

Why is one writer mutex plus one shared_mutex
acceptable here? Why must Checkpoint take the
writer mutex first? What breaks with concurrent
writers? What race did TSan find? How would you
allow readers during snapshotting?

Scale

How would you go to 1B vectors (sharding,
DiskANN, quantization)? Where does the GPU fit?
What would change for disk-resident data?

Process

How did you split the work? A design decision you
reversed, and why? What did you cut?
