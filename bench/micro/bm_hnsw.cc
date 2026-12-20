#include <benchmark/benchmark.h>

#include <cstdint>
#include <map>
#include <memory>
#include <random>
#include <vector>

#include "distance/distance.h"
#include "index/hnsw.h"
#include "index/visited_pool.h"
#include "query/strategies.h"
#include "roaring/roaring.hh"

using namespace vecdb;

namespace {

constexpr uint32_t kN = 20000;
constexpr uint32_t kQueries = 256;
constexpr size_t kK = 10;

std::vector<float> gaussian(uint32_t rows, uint32_t dim, uint64_t seed) {
  std::mt19937_64 g(seed);
  std::normal_distribution<float> nd(0.f, 1.f);
  std::vector<float> v(size_t{rows} * dim);
  for (float& x : v) x = nd(g);
  return v;
}

struct Fixture {
  uint32_t dim;
  std::vector<float> data, queries;
  std::unique_ptr<HnswIndex> idx;
  std::map<int, roaring::Roaring> filters;  // key: selectivity in permille

  explicit Fixture(uint32_t d)
      : dim(d), data(gaussian(kN, d, 1)), queries(gaussian(kQueries, d, 2)) {
    idx = std::make_unique<HnswIndex>(dim, HnswParams{}, l2_sq(detect_simd()), kN);
    for (uint32_t i = 0; i < kN; ++i) idx->insert(&data[size_t{i} * dim]);
    for (int permille : {10, 100, 500}) {
      std::mt19937 g(100 + permille);
      roaring::Roaring r;
      for (uint32_t i = 0; i < kN; ++i)
        if (g() % 1000 < static_cast<uint32_t>(permille)) r.add(i);
      filters.emplace(permille, std::move(r));
    }
  }
  const float* query(size_t i) const { return &queries[(i % kQueries) * dim]; }
};

Fixture& fixture(uint32_t dim) {
  static std::map<uint32_t, std::unique_ptr<Fixture>> cache;
  auto& f = cache[dim];
  if (!f) f = std::make_unique<Fixture>(dim);
  return *f;
}

void set_counters(benchmark::State& s, const SearchStats& st) {
  const double q = static_cast<double>(s.iterations());
  s.counters["dist_comps/q"] = static_cast<double>(st.dist_comps) / q;
  s.counters["hops/q"] = static_cast<double>(st.hops) / q;
  s.counters["visited/q"] = static_cast<double>(st.visited) / q;
}

}  // namespace

static void BM_HnswInsert(benchmark::State& s) {
  const auto dim = static_cast<uint32_t>(s.range(0));
  const auto data = gaussian(kN, dim, 1);
  for (auto _ : s) {
    HnswIndex idx(dim, HnswParams{}, l2_sq(detect_simd()), kN);
    for (uint32_t i = 0; i < kN; ++i) idx.insert(&data[size_t{i} * dim]);
    benchmark::DoNotOptimize(idx.size());
  }
  s.SetItemsProcessed(static_cast<int64_t>(s.iterations()) * kN);
}
BENCHMARK(BM_HnswInsert)->Arg(32)->Arg(128)->Iterations(1)->Unit(benchmark::kSecond);

static void BM_HnswSearch(benchmark::State& s) {
  Fixture& f = fixture(static_cast<uint32_t>(s.range(0)));
  const auto ef = static_cast<size_t>(s.range(1));
  SearchStats st;
  size_t i = 0;
  auto all = [](NodeId) { return true; };
  for (auto _ : s)
    benchmark::DoNotOptimize(f.idx->search(f.query(i++), kK, ef, all, FilterMode::Strict, &st));
  set_counters(s, st);
}
BENCHMARK(BM_HnswSearch)
    ->ArgsProduct({{32, 128}, {10, 50, 100, 200}})
    ->ArgNames({"dim", "ef"})
    ->Unit(benchmark::kMicrosecond);

static void BM_HnswFiltered(benchmark::State& s) {
  Fixture& f = fixture(static_cast<uint32_t>(s.range(0)));
  const auto strat = static_cast<Strategy>(s.range(1));
  const roaring::Roaring& passing = f.filters.at(static_cast<int>(s.range(2)));
  SearchStats st;
  size_t i = 0;
  for (auto _ : s)
    benchmark::DoNotOptimize(search_filtered(strat, *f.idx, f.query(i++), kK, 100, passing, &st));
  set_counters(s, st);
}
// strategy: 0 Pre, 1 Post, 2 TraverseStrict, 3 TraversePermissive; sel in permille.
BENCHMARK(BM_HnswFiltered)
    ->ArgsProduct({{32, 128}, {0, 1, 2, 3}, {10, 100, 500}})
    ->ArgNames({"dim", "strategy", "sel_permille"})
    ->Unit(benchmark::kMicrosecond);

static void BM_VisitedPoolAcquireRelease(benchmark::State& s) {
  VisitedPool pool;
  pool.release(pool.acquire());
  for (auto _ : s) {
    auto v = pool.acquire();
    benchmark::DoNotOptimize(v.get());
    pool.release(std::move(v));
  }
}
BENCHMARK(BM_VisitedPoolAcquireRelease);

static void BM_VisitedListReset(benchmark::State& s) {
  VisitedList v;
  for (auto _ : s) {
    v.reset(kN);
    v.mark(7);
    benchmark::DoNotOptimize(v.visited(7));
  }
}
BENCHMARK(BM_VisitedListReset);

BENCHMARK_MAIN();
