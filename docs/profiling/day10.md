# Day 10 A: AVX2+FMA distance kernels

Kernels: `src/distance/avx2.cc` (target attribute on those functions only, so the binary still runs
without AVX2). Command (release preset):

    build/release/bm_distance --benchmark_repetitions=10 --benchmark_report_aggregates_only=true

Median of 10 reps, ns/op, release preset (-O3, no -ffast-math, so the scalar loop does not
vectorize). Box was shared by 3 agents on 2 cores, so treat as noisy; re-measure on the laptop.

| kernel | d=128 scalar | d=128 AVX2 | speedup | d=960 scalar | d=960 AVX2 | speedup |
|---|---|---|---|---|---|---|
| L2 | 54.1 | 6.03 | 9.0x | 484 | 47.1 | 10.3x |
| dot | 42.7 | 5.34 | 8.0x | 478 | 40.4 | 11.8x |

Done-when targets (>= 3x at d=128, >= 4x at d=960): met by a wide margin.

Accuracy (max relative error vs double reference, dims 1..960, 50 random pairs each): scalar
l2 1.3e-6, dot 1.2e-6, cosine 1.6e-7; AVX2 l2 2.1e-7, dot 6.3e-7, cosine 7.6e-8 (all < 1e-5).
Cosine uses a denominator floor of 1 (1 - cos cancels to ~0 for parallel vectors).
