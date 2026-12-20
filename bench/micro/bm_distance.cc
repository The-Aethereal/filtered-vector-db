// Scalar vs AVX2 distance kernels. Run the release preset only.
#include <benchmark/benchmark.h>

#include <random>
#include <vector>

#include "distance/distance.h"

namespace {

void run(benchmark::State& state, vecdb::DistFn fn) {
  const size_t dim = static_cast<size_t>(state.range(0));
  std::mt19937 rng(1);
  std::uniform_real_distribution<float> u(-1.f, 1.f);
  std::vector<float> a(dim), b(dim);
  for (auto& x : a) x = u(rng);
  for (auto& x : b) x = u(rng);
  const float* pa = a.data();
  const float* pb = b.data();
  for (auto _ : state) {
    benchmark::DoNotOptimize(pa);
    benchmark::DoNotOptimize(pb);
    benchmark::DoNotOptimize(fn(pa, pb, dim));
  }
}

void L2Scalar(benchmark::State& s) { run(s, vecdb::l2_sq(vecdb::SimdLevel::Scalar)); }
void L2Avx2(benchmark::State& s) { run(s, vecdb::l2_sq(vecdb::SimdLevel::AVX2)); }
void DotScalar(benchmark::State& s) { run(s, vecdb::neg_dot(vecdb::SimdLevel::Scalar)); }
void DotAvx2(benchmark::State& s) { run(s, vecdb::neg_dot(vecdb::SimdLevel::AVX2)); }

}  // namespace

BENCHMARK(L2Scalar)->Arg(128)->Arg(960);
BENCHMARK(L2Avx2)->Arg(128)->Arg(960);
BENCHMARK(DotScalar)->Arg(128)->Arg(960);
BENCHMARK(DotAvx2)->Arg(128)->Arg(960);
