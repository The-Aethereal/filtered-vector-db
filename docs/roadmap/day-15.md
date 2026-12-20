# Day 15

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 15 · A — Planner v2 (zero-DC local probe)

**Learn.** Planner v2. Planner v1 uses global selectivity, which misleads you for correlated
filters. v2 adds a cheap probe that measures the local selectivity near the query, which is
what really decides how traversal will behave. Getting “the first ~64 unfiltered
candidates” would mean running a small HNSW search, which costs on the order of a
thousand distance computations on SIFT1M, not 64. A cheaper probe: every traversal does
the upper-layer descent anyway, so reuse it, then check the filter on the level-0 entry’s 1and 2-hop neighbors. That’s bit tests only (≤ M0 + M0²), with no extra distance
computations.
Only probe in the uncertain middle. When very few pass overall (below the pre-filter
cutoff, roughly 1–2% of N), just pre-filter, because any probe is overhead next to a 1,000vector scan.
ACORN’s two-hop idea (§5) is a stretch goal. When a node has too few passing neighbors,
also look at its neighbors’ neighbors. That raises the effective degree from about d̄ × s
towards d̄² × s, which reconnects the islands. Read: ACORN §5 (two-hop expansion).

**Build.** Planner v2 probe, only when |S| is above the pre-filter cutoff: pass rate over the
level-0 entry’s 1- and 2-hop neighborhood after the shared upper-layer descent (predicate
checks only) → local selectivity; stretch: two-hop expansion.

**Tasks.**
Planner v2 probe: reuse the upper-layer descent; pass rate over the level-0 entry’s 1–
2-hop neighbors (≤ M0 + M0² bit tests, 0 extra DCs) → local selectivity → table lookup
Include the probe’s time in every planner measurement
Only when |S| is above the pre-filter cutoff; no probe at 0.1%
Check the anti-correlated regime: planner recall ≥ 0.90 at all 5 selectivities; show that
v1 fails at least one
Stretch, only if ahead: ACORN-style two-hop expansion

**Done when.** Anti-correlated regime: planner recall ≥ 0.90 at all 5 selectivities (v1 fails at
least one); no probe runs at 0.1%; reported planner QPS includes probe cost.




## Day 15 · B — NUMA thread scaling, sync benchmarks, data staging, final jobs

**Learn.** NUMA. Big servers often have two CPU sockets, each with its own memory. NUMA
(non-uniform memory access) means a core reading the other socket’s memory is
noticeably slower. So when measuring how QPS grows with threads, pin threads and
memory in place:

• numactl --cpunodebind=0 --membind=0 keeps everything on socket 0
• taskset pins to specific cores; pick cores that numactl -H shows on node 0, and
record them in the results JSON

• lscpu shows the layout
Expect near-linear scaling up to the physical cores of one socket.
Insert speed per SyncPolicy. Compare insert speed under each SyncPolicy on local NVMe
and on a network file system; fsync on network storage can be far slower.
Final runs need a whole node, and the queue can take many hours, so submit them
tonight. Compute nodes may have no internet, so today is also the day to download the
embedding model and arXiv data on the login node. Read: man numactl ; Gregg, Systems
Performance, ch. 6 (CPUs).

**Build.** QPS vs threads (1–64, pinned); insert throughput per SyncPolicy on local NVMe vs
network FS; download the arXiv metadata dump and sentence-transformers model on the
login node; at end of day, submit the final-run sbatch jobs so queue time lands overnight.

**Tasks.**
QPS vs threads (1–64), pinned with numactl / taskset
Insert throughput per SyncPolicy, on local NVMe vs a network FS
Two small charts in results/ , one explanatory paragraph each
Download the arXiv metadata dump and the sentence-transformers model to scratch,
on the login node
End of day: submit the final-run sbatch jobs (including the VectorForge 1M unfiltered
runs) so the queue wait happens overnight

**Done when.** Two small charts in results/ , one explanatory paragraph each; arXiv data
and model staged on scratch; final jobs queued.
