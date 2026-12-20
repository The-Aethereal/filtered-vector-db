# How-to: SIMD distance kernels

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

**Approach.** First look at what the compiler does on godbolt: the plain scalar loop doesn’t
vectorize at -O2/-O3 without -ffast-math , because floating-point addition isn’t
associative. Then write AVX2: _mm256_loadu_ps both inputs, subtract, _mm256_fmadd_ps
into 4 independent accumulators (FMA latency is ~4 cycles, so one accumulator stalls),
sum the accumulators, horizontal-add the 8 lanes, scalar loop for the tail. Do the same for
dot product, and write a single-pass cosine kernel that accumulates dot, ‖a‖² and ‖b‖²
together.

**Pitfalls.** Compiling the whole project with -mavx2 and then calling it on a CPU without
AVX2 (illegal instruction): isolate kernels in avx2.cc , dispatch at startup. -march=native
on the login node vs compute node: different CPUs. Benchmarks the compiler optimizes



away: use benchmark::DoNotOptimize . Alignment rarely matters with loadu on modern
CPUs; don’t spend time there. A zero vector has no cosine: define the result (e.g. distance
1) and test it.

**Test.** Accuracy vs a double-precision reference across odd dims; microbenchmark; endto-end QPS with recall within 0.002 of the scalar build and ≥ 99% top-10 overlap. FMA
rounds once where scalar code rounds twice, so near-ties break differently: identical ids
are not a valid test across kernels (they are within one kernel). Expect bigger wins on
GIST100k (960-d) than SIFT (128-d), because at 128-d graph traversal and cache misses
matter as much as arithmetic. That’s why prefetch helps too.
