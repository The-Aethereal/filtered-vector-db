# Day 10

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 10 · A — AVX2+FMA distance kernels (L2, dot, cosine)

**Learn.** SIMD means one instruction works on many numbers at once. With AVX2 a register
holds 8 floats, so one subtraction handles 8 dimensions together. Intrinsics are C++
functions that map straight to these instructions: _mm256_loadu_ps loads 8 floats, and
_mm256_fmadd_ps does a multiply and an add in one step (FMA).
Why doesn’t the compiler do it for you? Adding floats in a different order gives slightly
different results (around 1e-6), so the compiler won’t reorder your sum unless you allow it
with -ffast-math (or -fassociative-math , which GCC only honours together with fno-signed-zeros -fno-trapping-math ). Try both on godbolt.org and compare the
assembly.



Four accumulators. An FMA takes about 4 cycles to finish. With one running total, each
step waits for the previous one; with four totals they overlap. At the end, add the 8 lanes
together (a horizontal sum) and handle leftover dimensions (dim 7, say) with a plain loop.
Only avx2.cc gets -mavx2 -mfma , so the rest of the program still runs on CPUs without
AVX2.
Cosine (VectorForge FR2). Cosine distance = 1 − dot(a, b) / (‖a‖ · ‖b‖). The AVX2 version
accumulates dot, ‖a‖² and ‖b‖² in one pass. The index itself is unchanged: for
Metric::Cosine , vectors are normalised at insert and HNSW uses inner product; the
explicit kernel serves brute force and the tests. Euclidean distance is reported as
sqrt(l2_sq); squared L2 is used internally for ranking. Read: Intel Intrinsics Guide;
Compiler Explorer (godbolt.org); Agner Fog, Optimizing software in C++.

**Build.** AVX2+FMA l2_sq , neg_dot and cosine (scalar + AVX2), 4 accumulators, scalar
tail; enum class Metric { L2, InnerProduct, Cosine } in Options and the distance
module; bm_distance.cc .

**Tasks.**
Godbolt experiment: the scalar L2 loop with and without -ffast-math ; note what
changes
Write AVX2+FMA l2_sq and neg_dot in avx2.cc : 4 accumulators, horizontal sum of
8 lanes, scalar loop for the tail
Add Metric to Options and the distance module; add DistFn cosine(SimdLevel) : a
scalar version and an AVX2 version accumulating dot, ‖a‖² and ‖b‖² in one pass (~2 h)
Accuracy test vs a double-precision reference on dims {1, 7, 8, 15, 128, 960}: max
relative error < 1e-5 for L2, dot and cosine
bm_distance.cc (Google Benchmark, with DoNotOptimize ): ≥ 3× faster than -O2

scalar at d=128, ≥ 4× at d=960 (median of 10 reps)

**Done when.** Max relative error vs a double-precision reference < 1e-5 for dims {1, 7, 8, 15,
128, 960} on L2, dot and cosine; ≥ 3× faster than -O2 scalar at d=128 and ≥ 4× at d=960
(median of 10 reps).

## Day 10 · B — Crash-test harness and power-loss loop

**Learn.** Crash testing for real. To test crash safety you need to actually kill a running
database and check what survived.

• fork / exec (or posix_spawn ) is how one program starts another; Python’s
subprocess does it for you.



• SIGKILL ( kill -9 ) ends a process instantly, with no cleanup. Data already handed to
the OS with write() still reaches disk, though. So kill -9 tests catch logic bugs
but not missing fsyncs. Only the power-loss simulator tests those.

• waitpid collects the finished child’s exit status.
• A pipe lets the child report progress to the parent as it goes (“I acknowledged id
812”).
Read: Kerrisk, The Linux Programming Interface, ch. 20, 24–26.

**Build.** crash_child + crash_harness.py (dim = 16, M = 8, efC = 32); FaultEnv power-loss
loop.

**Tasks.**
crash_child : opens the DB in a temp dir on local disk; inserts id i with vector =

f(seed, i); after each OK, prints i and flushes; randomly calls Checkpoint() so some
kills land inside it
crash_harness.py : start the child, read acked ids, SIGKILL after a random 50–2,000

ms, reopen and verify: every acked id is present with the exact vector and attributes;
nothing beyond the last attempted insert (at most one un-acked record); Open()
never fails; a 100-query search runs; the DB accepts new inserts
Small config (dim 16, M 8, efC 32) for 500 runs, plus 20 runs at dim 128
Run several iterations in parallel on the sbatch node, each in its own temp dir on local
disk; 500 serial runs of ~3 s each sit right at the 30-minute limit
FaultEnv power-loss loop: 1,000 simulated power losses, 0 violations, checked against
the last synced LSN
Package it as an sbatch job that finishes in < 30 min
Sanity check: temporarily delete the Sync() call; the power-loss test must fail

**Done when.** 500 random kill -9 runs (some during Checkpoint) plus 20 at dim = 128: 0
lost acked records, 0 phantom records; 1,000 simulated power losses: 0 violations; runs as
an sbatch job in < 30 min.
