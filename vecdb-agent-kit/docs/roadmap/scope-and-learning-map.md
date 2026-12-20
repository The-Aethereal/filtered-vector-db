# Scope, chart hypothesis, learning map

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

1. Critique and final scope
Verdict: the core fits in 180 person-hours, but only if you cut the agent and neighbor
repair, build the measurement harness first, and fix the chart hypothesis. Your algorithm
skills will make HNSW fast to write. The time sinks will be tooling (Days 1–2), durability
correctness (Days 4–10) and making benchmarks trustworthy (Days 16–17).

Cut

• Agent stretch. It teaches LLM plumbing, not database internals, and needs an
embedding pipeline. The required arXiv paper-search application is in Final scope
instead (VectorForge FR10).



• Neighbor repair on delete. It is research-grade, and you can’t check its quality in the
time. Tombstones + full rebuild teach the same lesson: deletes damage graph
connectivity just like filters do.

• Separate cosine kernel for indexing. Indexing still normalises vectors and uses inner
product; a small explicit cosine kernel is in scope for VectorForge FR2 (brute force
and tests).

• NEON as required work. The benchmark machine is x86. NEON becomes an optional
Day 18 task for whoever has the Mac.

Add
1. Benchmark harness and exact ground truth on Day 2, before HNSW. Everything
later is judged against it. The A100 computes exact filtered top-10 for 10k queries ×
every filter in about a minute.
2. Controlled filter correlation. Selectivity alone does not decide the chart. Whether
passing vectors are near the query matters as much. Generate three regimes:
independent (random), correlated (filter selects the query’s own k-means region) and
anti-correlated (filter selects a far region).
3. Two traversal variants, not one. Strict (only step through passing nodes) and
permissive (step through all nodes, only collect passing ones, as hnswlib’s filter
functor does). The difference is a single if , and the contrast is the most educational
result in the project.
4. An Env file-system abstraction with fault injection. kill -9 does not test fsync at
all (see How-to: Durability). Without this you can’t honestly claim power-loss safety.
5. Distance-computation (DC) counters in every search path. DCs are a hardwareindependent cost metric. They feed the planner’s cost model and survive noisy cluster
timings.
6. CI from Day 1 (GitHub Actions: Ubuntu GCC + Ubuntu Clang, plus an ASan/UBSan
job). This is half of the “software engineering” you said you’re missing.
7. An hnswlib reference run (Python, pip install hnswlib ) at identical parameters. It
tells you if your recall or QPS is off by an implementation bug versus by design. It is an
external reference line only, never part of the engine.



Reorder
Measurement → HNSW → WAL/recovery → filter strategies → snapshot/crash harness →
SIMD → concurrency/deletes → planner → final benchmarks. The planner comes last
because its thresholds are fitted from measured sweeps, not guessed. Snapshots come
before SIMD because loading a 1M index in seconds (instead of rebuilding it in ~10+
minutes) speeds up every later experiment.

Your chart hypothesis needs one correction
Strategy

What you predicted

What usually happens

Post-filter

Collapses at low
selectivity

Correct. With an oversample cap,
recall falls to near 0 at 0.1%. Without
a cap, latency explodes instead

Pre-filter (brute force over
the bitmap)

Wins when very few
pass

Correct. At 0.1% of 1M it scans 1,000
vectors, exact and fast. Its cost
grows linearly; it loses past roughly
1–5%

Strict traversal

Loses recall in the
middle

Loses recall at the low end, not the
middle. The subgraph of passing
nodes breaks apart once d̄ × s drops
below ~1, where d̄ is the measured
mean level-0 degree (below M0 = 32,
because the heuristic prunes). The
knee is near s ≈ 1/d̄: an order-ofmagnitude guide, not a law, since
HNSW graphs aren’t random graphs.
It’s a percolation threshold

Permissive traversal

(not in your plan)

Keeps recall but slows down as s
falls: it visits ~1/s nodes per useful
one. Often the best in the 5–100%
range

Planner

Tracks the best line

Achievable for the independent
regime with selectivity alone.
Correlated and anti-correlated
filters need a per-query probe
(planner v2)



So the real “middle-range” story is a QPS crossover between pre-filter and permissive
traversal, plus a recall cliff for strict traversal. The anti-correlated regime is where
everything except pre-filter struggles. Treat whatever you measure as the finding. If the
data disagrees with this table, that belongs in the README, not hidden.

Final scope
Component

Final scope

Owner

Priority

Infra

CMake + presets, GoogleTest,
Google Benchmark, vendored
CRoaring amalgamation,
GitHub Actions CI, clangformat, warnings as errors,
SLURM scripts

A: CMake, presets, CI,
CRoaring, clangformat; B: cluster,
SLURM scripts, data
scripts (each reviews
the other)

Must

Harness

fvecs/ivecs I/O, brute force,
recall@k, GPU exact ground
truth, attribute generator (3
regimes), results JSON + plot

A: brute force/recall;
B: GPU/Python

Must

Index

HNSW from scratch: heuristic
neighbor selection, flat
memory layout, visited-list
pool, hash-derived levels, DC
counters, per-query search
budget

A

Must

Metadata

Columns + one Roaring bitmap
per (attribute, value), time
buckets, filter AST → bitmap

B

Must

Durability

Env + RecordingEnv +

B writes; A writes the
WAL reader/recovery

Must

FaultInjectionEnv , CRC32C

WAL, snapshot with
tmp+fsync+rename,
checkpoint + WAL rotation,
recovery



Component

Final scope

Owner

Priority

Crash
testing

kill -9 harness (500 runs),

B

Must

byte-level
truncation/corruption fuzz,
simulated power loss

Filtering

Pre, post, strict traversal,
permissive traversal

A

Must

Planner

v1: exact selectivity from
bitmap + measured lookup
table + fallback. v2: per-query
local-selectivity probe (0 extra
DCs)

A

v1 Must, v2
Should

SIMD

AVX2+FMA L2, dot and cosine,
runtime dispatch, prefetch in
search

A (B benchmarks)

Must (it’s ~1.5
days)

CLI

vecdb_cli : bulk build ,

B

Must

B

Should

insert , delete , search ,
checkpoint , stats

(VectorForge FR6, FR8)
Concurrency

writer_mutex +
std::shared_mutex , single

writer / many readers, perthread visited pools, TSan
stress test
Deletes

Tombstones as a filter, DELETE
WAL records, id map;
compaction = rebuild + new
snapshot

B (forces B into
HNSW internals)

Tombstones
Should,
compaction
Could

Application

arXiv abstracts embedded on
the A100 with year/category
metadata, loaded with

B: data +
embeddings; A: demo
script

Must

vecdb_cli build --metric
cosine , plus
scripts/paper_search.py

(VectorForge FR10)



Component

Final scope

Owner

Priority

Stretch

ACORN-style two-hop
expansion; NEON; pybind11
bindings

Whoever is ahead

Could

2. Learning map
Learn each skill the day you first need it, to the depth in the table, and no deeper. Rule of
thumb: 30–60 minutes of reading, then build, then return to the resource when stuck.
Day

Skill

Why it
matters here

Minimum depth

Resources

1

Git + GitHub
flow

Two people,
one repo,
daily merges

Branches, PRs, rebase vs merge,
resolving conflicts, protected
main , squash merge

Pro Git ch. 2–3 (gitscm.com/book); “Oh Shit,
Git!?!”

1

Modern
CMake

Every build,
test and
benchmark
goes through
it

Targets,

“An Introduction to Modern
CMake”
(cliutils.gitlab.io/moderncmake); CMake docs: cmakepresets(7)

All compute
lives on the
cluster

ssh config + keys, VS Code
Remote-SSH, tmux , srun -pty , sbatch , --exclusive ,

1

Remote dev +
SLURM

target_link_libraries with

PUBLIC/PRIVATE, FetchContent
(configured on the login node),
vendoring a library, build types,
CMakePresets.json , option()
for SIMD/sanitizers

Your institute’s cluster docs;
SLURM Quick Start guide
(slurm.schedmd.com)

module load

1

CI (GitHub
Actions)

Catches
“works on my
machine”
between
Mac Clang
and Linux
GCC

One workflow, a build matrix,
caching optional

GitHub Actions docs:
“Building and testing C++”
quickstarts

1–2

GoogleTest

Every
acceptance
check
becomes a
test

TEST , TEST_F , EXPECT_* vs

GoogleTest Primer +
Advanced guide
(google.github.io/googletest)

ASSERT_* , parameterized tests
( TEST_P ), ctest +
gtest_discover_tests



Day

Skill

Why it
matters here

Minimum depth

Resources

1–2

Binary file
formats

fvecs/ivecs,
WAL,
snapshot

Little-endian layout, memcpy
instead of pointer casts (strict
aliasing), static_assert on
struct sizes

TEXMEX corpus page
(format description);
cppreference:

-

Clang docs:
AddressSanitizer, UBSan;
google/sanitizers wiki

2

Sanitizers
(ASan, UBSan)

Graph code
is full of offby-one and
use-afterfree risks

fsanitize=address,undefined ,

reading a report, a CMake
preset per sanitizer

std::bit_cast

2

Python on
GPU (uv,
NumPy,
PyTorch)

Ground
truth, kmeans,
plotting. AI
may write
this
boilerplate

Chunked matmul, torch.topk ,
masking, saving .ivecs

PyTorch docs: torch.cdist /
topk ; uv docs

3–5

HNSW

The core
index

Algorithms 1–5 of the paper,
especially the neighborselection heuristic (Alg. 4) and
why it helps clustered data

Malkov & Yashunin,
arXiv:1603.09320; read
hnswlib’s hnswalg.h only
after your version works

3–5

Debugger
(gdb/lldb)

You will hit a
segfault in
graph code

Breakpoints, bt , watchpoints,
conditional breakpoints,
debugging a test binary

“Beej’s Quick Guide to GDB”;
LLDB tutorial (lldb.llvm.org)

3

Roaring
bitmaps

Metadata
filters

Array vs bitmap vs run
containers, why AND/OR are
fast, cardinality() is exact

Lemire et al., “Better bitmap
performance with Roaring
bitmaps” (2016); CRoaring
README (C++
roaring::Roaring API)

4

File I/O
durability

The WAL is
only correct
if you know
what write
doesn’t
promise

Page cache; write vs fsync vs
fdatasync ; fsync the directory
after create/rename; rename is
atomic; process crash ≠ power
loss; macOS needs

Dan Luu, “Files are hard”;
Pillai et al., “All File Systems
Are Not Created Equal”
(OSDI ‘14); SQLite “Atomic
Commit In SQLite”

WAL format
and recovery

Length-prefixed records,
CRC32C over header+payload,
torn-tail detection, LSNs, writeahead ordering

4–5

WAL design +
checksums

F_FULLFSYNC

LevelDB
doc/log_format.md ; Ross

Williams, “A Painless Guide to
CRC Error Detection
Algorithms”



Day

Skill

Why it
matters here

Minimum depth

Resources

6

Profiling with
perf

Find where
time goes
instead of
guessing

perf stat (IPC, cachemisses), perf record -g +
perf report , flame graphs, -

Brendan Gregg’s perf
examples page +
FlameGraph repo

fno-omit-frame-pointer

8

Bulk binary
I/O

Fast
snapshot
load

A read loop into a 64-bytealigned heap buffer: repeat
read() until the buffer is full or
EOF, because one call may
return fewer bytes and Linux
caps a call at ~2 GB (512 MB
loads in about a second from
local disk). Know why mmap was
rejected: a read-only mapping
can’t grow when Insert()
appends

man 2 read ; on the mmap
trade-off: Crotty et al., “Are
You Sure You Want to Use
MMAP in Your DBMS?” (CIDR
‘22)

8–9

Filtered
vector search

The project’s
research
question

Pre/post/in-graph filtering, why
graphs disconnect, ACORN’s
predicate-agnostic two-hop
idea

ACORN (Patel et al., SIGMOD
‘24, arXiv:2403.04871);
Qdrant “Filtrable HNSW”
article; Weaviate blog on
ACORN; Filtered-DiskANN
(WWW ‘23)

10

Processes and
signals

Crash
harness

fork / exec or posix_spawn ,
SIGKILL semantics, waitpid ,
pipes

Kerrisk, The Linux
Programming Interface ch.
20, 24–26

10

SIMD
intrinsics
(AVX2/FMA)

2–4× faster
distance
kernels

__m256 , _mm256_loadu_ps ,

Intel Intrinsics Guide;
Compiler Explorer
(godbolt.org); Agner Fog,
Optimizing software in C++

_mm256_fmadd_ps , horizontal

sum, multiple accumulators, tail
handling, -mavx2 -mfma vs march=native

10

Floating-point
reassociation

Explains why
the compiler
won’t
vectorize
your scalar
loop

Why reductions need -ffastmath ; on GCC, -fassociativemath only takes effect together
with -fno-signed-zeros -fnotrapping-math . The production
kernels use intrinsics and need
neither; result differences ~1e-6

Godbolt experiment: same
loop with and without ffast-math



Day

Skill

Why it
matters here

Minimum depth

Resources

10,
16

Benchmarking
methodology

Makes the
final chart
trustworthy

Warm-up, repetitions, median +
spread, pinning,
DoNotOptimize , fixed seeds,
recording environment

Google Benchmark user
guide; Aumüller et al., “ANNBenchmarks” (2018);
Mytkowicz et al., “Producing
Wrong Data Without Doing
Anything Obviously Wrong!”
(ASPLOS ‘09)

13

Concurrency
+ TSan

Single writer,
many
readers

std::shared_mutex , a fixed

Williams, C++ Concurrency in
Action ch. 3–4; Clang
ThreadSanitizer docs

lock order, data races vs race
conditions, thread_local ,
false sharing, fsanitize=thread

14

Cost-based
planning

Planner

15

NUMA +
thread scaling

Multi-thread
QPS on a 2socket node

17

Sentence
embeddings

arXiv
application
(VectorForge
FR10)

Cardinality, cost models, why
estimates fail under correlation

CMU 15-445 (Pavlo) lectures
on query planning &
optimization

numactl --cpunodebind --

man numactl ; Gregg,

membind , taskset , lscpu

Systems Performance ch. 6
(CPUs)

topology
Loading a sentencetransformers model offline,
batched GPU encoding,
normalised embeddings for
cosine

Sentence Transformers docs
(sbert.net)
