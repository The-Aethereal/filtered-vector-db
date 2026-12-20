# Day 16

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 16 · ↔ — Final benchmarks

**Learn.** A chart is only as good as the way it was measured. The rules from Section 7:



• A whole node with nothing else on it, one pinned thread
• A warm-up pass before timing; 5 repetitions, report the median with min–max bars
• Fixed random seeds
• Compare strategies at equal recall, or a fast-but-wrong strategy looks great
• Every number comes from a JSON file that records the commit, compiler, CPU and
parameters; no hand-edited numbers
The GPU brute-force line measures batched throughput, which is a different thing from
per-query CPU latency, so label it that way. Read: Google Benchmark user guide; Aumüller
et al., “ANN-Benchmarks” (2018); Mytkowicz et al., ASPLOS ‘09.

**Build.** Final runs (queued on Day 15) on a whole node of the agreed partition: SIFT1M, 3
regimes, 10k queries, 5 repetitions; VectorForge unfiltered runs at N = 1k, 10k, 100k
(SIFT1M prefixes) and 1M; GPU brute-force reference (short GPU job); hnswlib reference.

**Tasks.**
Run the final jobs on a whole node of the agreed partition: SIFT1M, 3 regimes, 10k
queries, 5 repetitions; pin the single thread to a core that numactl -H shows on node
0 before using --membind 0 , and record the core in the JSON
VectorForge unfiltered scaling: N = 1k, 10k, 100k, 1M; record Recall@10, mean and p99
latency, build time, RSS and index bytes, and speedup = brute-force latency / HNSW
latency at recall ≥ 0.90 and ≥ 0.95
GPU brute-force reference (a short GPU job)
hnswlib reference at identical parameters
Commit results/final_*.json with environment metadata
plot.py draws the final charts from the JSON only


**Done when.** results/final_*.json committed with environment metadata (including
the 1k/10k/100k/1M unfiltered table); plot.py draws the final charts from JSON only.
