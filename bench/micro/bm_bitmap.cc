#include <benchmark/benchmark.h>

#include <cstdint>
#include <random>

#include "meta/metadata_store.h"

using namespace vecdb;

namespace {

constexpr uint32_t kRows = 1000000;

struct Data {
  MetadataStore store{Schema{{"sel", "category", "day", "cluster", "ten"}}};
  roaring::Roaring live;
  Data() {
    std::mt19937 g(12345);
    for (uint32_t i = 0; i < kRows; ++i) {
      auto r = [&](uint32_t n) { return static_cast<uint32_t>(g() % n); };
      AttrValue av[5] = {{0, r(1000)}, {1, r(100)}, {2, r(365)}, {3, r(1000)}, {4, i % 10}};
      store.put(i, av);
      live.add(i);
    }
  }
};

Data& data() {
  static Data d;
  return d;
}

}  // namespace

static void BM_Eq10pct(benchmark::State& s) {
  Data& d = data();
  FilterExpr e = Eq{4, 3};
  for (auto _ : s) benchmark::DoNotOptimize(d.store.eval(e, d.live).cardinality());
}
BENCHMARK(BM_Eq10pct);  // target < 1 ms

static void BM_In100Clusters(benchmark::State& s) {
  Data& d = data();
  In in{3, {}};
  for (uint32_t i = 0; i < 100; ++i) in.vs.push_back(i * 10);
  FilterExpr e = in;
  for (auto _ : s) benchmark::DoNotOptimize(d.store.eval(e, d.live).cardinality());
}
BENCHMARK(BM_In100Clusters);  // target < 2 ms

static void BM_Eq10pctCardinality(benchmark::State& s) {
  Data& d = data();
  FilterExpr e = Eq{4, 3};
  for (auto _ : s) benchmark::DoNotOptimize(d.store.cardinality(e, d.live));
}
BENCHMARK(BM_Eq10pctCardinality);  // no materialisation; compare with BM_Eq10pct

static void BM_In100ClustersCardinality(benchmark::State& s) {
  Data& d = data();
  In in{3, {}};
  for (uint32_t i = 0; i < 100; ++i) in.vs.push_back(i * 10);
  FilterExpr e = in;
  for (auto _ : s) benchmark::DoNotOptimize(d.store.cardinality(e, d.live));
}
BENCHMARK(BM_In100ClustersCardinality);  // compare with BM_In100Clusters

BENCHMARK_MAIN();
