# Risks, buffers and the cut list

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

Four partial buffer days are built in (7, 12, 17, 20, roughly 15% of the time). The biggest risk
is not any algorithm. It’s losing Days 1–3 to tooling and then running every later phase late.
#

Risk

Likelihood

Early warning sign

Response

1

Tooling/cluster
setup eats the first
days (Windows
laptop, SLURM,
CMake)

High

Day 1 ends without
green CI on the
cluster

Stop all feature work
until Gate 0. Use
Remote-SSH for
both; no native
Windows build. Ask
the cluster admins
about perf on Day 1,
not Day 6, along with
compute-node
internet access and
which partition to
use for CPU
benchmarks

2

Subtle HNSW bug
keeps recall low

Medium

Recall < 0.9 at
ef=100 on 100k, or
recall drops as N
grows

Test on 1k → 10k →
100k; compare
degree and level
stats with hnswlib;
check back-link
shrinking and the
entry-point update
first

3

Durability rabbit
hole

Medium

Day 10 harness still
failing on Day 11

Keep the kill -9
harness + truncation
fuzz; drop powerloss simulation to
the cut list;
document the gap
honestly



#

Risk

Likelihood

Early warning sign

Response

4

Noisy cluster
benchmarks

High

Run-to-run QPS
spread > 10%

A whole node on the
agreed partition
(queue time
measured on Day 1;
final jobs submitted
on Day 15 evening),
pinned threads, 5
repetitions, median.
Report DC counts as
the hardwareindependent backup
metric

5

The chart doesn’t
show the
hypothesized
shape

Medium

Day 9 preliminary
chart looks flat or
odd

First re-verify
ground truth (Gate 0
again). If GT is right,
the data is the
finding: write it up

6

Build time of a
scalar singlethreaded 1M index
slows iteration

Medium

> 20 min per build

Develop on 100k; run
1M builds as
overnight sbatch
jobs and load them
from snapshots (Day
8)

7

Integration
conflicts between
the two halves

Medium

PRs open > 1 day,
big merge conflicts

Small PRs, interfaces
agreed in headers
first (stub + test,
then implement)

8

Scope creep into
stretch work

High for strong
programmers

Anyone working on
ACORN/NEON
before Gate 2

Stretch work only
after the gate of the
current phase
passes



#

Risk

Likelihood

Early warning sign

Response

9

One person blocks
the other

Medium

“Waiting for X” in
the daily sync

Each depends on an
interface, not an
implementation:
stub it and keep
going (e.g., A uses an
in-memory WAL fake
until B’s lands)

10

fsync behaves
oddly on network
storage

Medium

fsync takes > 10 ms,
or tests pass on
/tmp and fail in
$HOME

All durability tests
on node-local disk;
note the FS type in
results

11

Embedding model
or arXiv data can’t
be downloaded on
compute nodes (no
internet)

Medium

Download fails
inside a GPU sbatch
job

Download the model
and arXiv data on
the login node by
Day 15; fall back to a
200k-paper subset if
embedding time is
short

What to cut if you fall behind (cut in this order)
1. NEON kernel
2. pybind11 bindings
3. ACORN-style two-hop expansion
4. Thread-scaling and sync-policy mini-benchmarks (Day 15 B)
5. Planner v2 (keep v1 + fallback; describe correlation as a known limitation)
6. Compaction (keep tombstones)
7. Anti-correlated regime (keep independent + correlated)
8. Simulated power loss via FaultInjectionEnv (keep kill -9 + truncation fuzz, and
state the gap)
9. Deletes entirely
10. Concurrency (single-threaded DB)



Never cut: hand-written HNSW checked against brute force; WAL + recovery + the kill
-9 harness; all four strategies plus planner v1; SIMD (it’s ~1.5 days with a clear payoff); the
final chart with the Section 7 methodology. Also never cut the VectorForge requirements:
the cosine kernel, the CLI with bulk build, the paper-search application, the
1k/10k/100k/1M benchmarks and DESIGN.md . If time runs short, cut from the ordered list
above first.
Decision points. At Gate 1 (Day 7), if more than one day behind, take cuts 1–3. At Gate 2
(Day 12), if still behind, take cuts 4–7. Record each cut in docs/adr/ with one sentence of
why. That record is itself good interview material. Cuts 9 and 10 also remove VectorForge
bonus points (dynamic deletion, multithreading), so take them only as a last resort.
