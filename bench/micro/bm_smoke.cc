// Placeholder so the Google Benchmark wiring is tested from Day 1. Real benchmarks: bm_distance,
// bm_bitmap.
#include <benchmark/benchmark.h>

#include "roaring/roaring.hh"

static void BM_RoaringAnd(benchmark::State& state) {
  roaring::Roaring a, b;
  for (uint32_t i = 0; i < 100000; i += 2) a.add(i);
  for (uint32_t i = 0; i < 100000; i += 3) b.add(i);
  for (auto _ : state) benchmark::DoNotOptimize((a & b).cardinality());
}
BENCHMARK(BM_RoaringAnd);
