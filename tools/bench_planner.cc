// bench_planner: the planner against every fixed strategy on generated clustered data, where the
// SIFT calibration does not help it.
//
//   bench_planner [--n 60000] [--dim 128] [--queries 200] [--set tune|report|final] [--noise 1.0]
//                 [--dir PATH]
//
// Vectors lie in 200 clusters (cosine). --noise is their spread: at 0.6 they are separate and easy,
// at 1.0 they touch, at 2.0 they overlap so much that a graph search needs more effort. Filters
// keep a share of them: at random, in the clusters nearest to the query, or in the farthest. Then
// half of the vectors are deleted and it runs again. Rules are tuned on --set tune and judged on
// --set final: other queries, same data. The exact scan is the reference for recall. Exit code 1
// if auto is "clearly worse" anywhere: recall below 0.98 although it took more than 0.8 of the
// scan's time. --dir keeps the database for a next run.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "vecdb/db.h"

using namespace vecdb;

namespace {

constexpr uint32_t kClusters = 200;

[[noreturn]] void Die(const std::string& m) {
  std::fprintf(stderr, "bench_planner: %s\n", m.c_str());
  std::exit(2);
}

struct Data {
  uint32_t dim;
  std::vector<std::vector<float>> centers;
  float noise;
  Data(uint32_t d, float spread) : dim(d), noise(spread) {
    std::mt19937 rng(1);
    std::normal_distribution<float> g;
    for (uint32_t c = 0; c < kClusters; ++c) {
      centers.emplace_back(dim);
      for (float& x : centers.back()) x = g(rng);
    }
  }
  std::vector<float> Point(uint64_t seed, uint32_t cluster) const {
    std::mt19937 rng(static_cast<uint32_t>(seed * 2654435761u + 7));
    std::normal_distribution<float> g(0, noise);
    std::vector<float> v = centers[cluster];
    for (float& x : v) x += g(rng);
    return v;
  }
  // Clusters by distance from q, nearest first.
  std::vector<uint32_t> Order(const std::vector<float>& q) const {
    std::vector<std::pair<float, uint32_t>> d;
    for (uint32_t c = 0; c < kClusters; ++c) {
      float dot = 0, n = 0;
      for (uint32_t i = 0; i < dim; ++i) {
        dot += q[i] * centers[c][i];
        n += centers[c][i] * centers[c][i];
      }
      d.emplace_back(-dot / std::sqrt(n), c);
    }
    std::sort(d.begin(), d.end());
    std::vector<uint32_t> out;
    for (const auto& p : d) out.push_back(p.second);
    return out;
  }
};

struct Cell {
  double recall = 0, ms = 0;
};

std::unique_ptr<VecDB> OpenOrDie(const Options& o) {
  auto r = VecDB::Open(o);
  if (is_error(r)) Die(std::get<Status>(r).ToString());
  return std::get<std::unique_ptr<VecDB>>(std::move(r));
}

}  // namespace

int main(int argc, char** argv) {
  uint32_t n = 60000, dim = 128, queries = 200;
  float noise = 1.0f;
  std::string set = "report", dir;
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::string k = argv[i], v = argv[i + 1];
    if (k == "--n") {
      n = static_cast<uint32_t>(std::stoul(v));
    } else if (k == "--dim") {
      dim = static_cast<uint32_t>(std::stoul(v));
    } else if (k == "--queries") {
      queries = static_cast<uint32_t>(std::stoul(v));
    } else if (k == "--set") {
      set = v;
    } else if (k == "--noise") {
      noise = std::stof(v);
    } else if (k == "--dir") {
      dir = v;
    } else {
      Die("unknown flag " + k);
    }
  }
  if (set != "tune" && set != "report" && set != "final") Die("--set: tune, report or final");
  const uint64_t first_query = set == "tune"     ? 1000000000
                               : set == "report" ? 2000000000
                                                 : 3000000000;
  const bool keep = !dir.empty();
  if (!keep) {
    dir = (std::filesystem::temp_directory_path() / "bench_planner").string();
    std::filesystem::remove_all(dir);
  }

  const Data data(dim, noise);
  Options o;
  o.dir = dir;
  o.dim = dim;
  o.metric = Metric::Cosine;
  o.schema.attrs = {"cluster", "random"};
  o.sync = SyncPolicy::None;
#ifdef VECDB_HAS_BATCH
  o.checkpoint_every = 0;
#endif
  if (!std::filesystem::exists(dir)) {
    auto db = OpenOrDie(o);
    std::mt19937 rng(5);
    for (uint32_t i = 0; i < n; ++i) {
      const uint32_t c = static_cast<uint32_t>(rng() % kClusters);
      const AttrValue at[] = {{0, c}, {1, static_cast<uint32_t>(rng() % 1000)}};
      if (!db->Insert(i, data.Point(i, c), at).ok()) Die("insert");
    }
    if (!db->Checkpoint().ok()) Die("checkpoint");
  }
  const std::string copy = dir + ".deleted";
  int worse = 0;
  constexpr Strategy kAll[] = {Strategy::Pre, Strategy::Post, Strategy::TraverseStrict,
                               Strategy::TraversePermissive, Strategy::Auto};
  std::printf("%u x %u-d, noise %.1f, %u queries (%s)\n%-9s %-7s %5s |", n, dim,
              static_cast<double>(noise), queries, set.c_str(), "data", "passing", "share");
  for (Strategy s : kAll) std::printf(" %-14s|", strategy_name(s));
  std::printf(" auto ran\n");
  for (const bool deleted : {false, true}) {
    if (deleted) {
      std::filesystem::remove_all(copy);
      std::filesystem::copy(dir, copy);
      o.dir = copy;
    }
    auto db = OpenOrDie(o);
    if (deleted) {
      std::mt19937 rng(9);
      for (uint32_t i = 0; i < n; ++i)
        if (rng() % 2 && !db->Remove(i).ok()) Die("remove");
    }
    for (const std::string kind : {"all", "random", "near", "far"})
      for (const double share : {1.0, 0.5, 0.3, 0.2, 0.1, 0.05, 0.02}) {
        if ((kind == "all") != (share == 1.0)) continue;
        std::map<Strategy, Cell> cells;
        std::map<std::string, int> ran;
        for (uint32_t q = 0; q < queries; ++q) {
          const std::vector<float> v = data.Point(first_query + q, (q * 7) % kClusters);
          FilterExpr f = True{};
          if (kind == "random") {
            f = Range{1, 0, static_cast<uint32_t>(share * 1000) - 1};
          } else if (kind != "all") {
            auto order = data.Order(v);
            if (kind == "far") std::reverse(order.begin(), order.end());
            order.resize(static_cast<size_t>(share * kClusters));
            f = In{0, order};
          }
          float worst = 0;
          for (Strategy s : kAll) {
            (void)db->Search(v, 10, f, s);  // warm
            SearchStats st;
            const auto t0 = std::chrono::steady_clock::now();
            auto res = db->Search(v, 10, f, s, &st);
            const std::chrono::duration<double, std::milli> ms =
                std::chrono::steady_clock::now() - t0;
            if (is_error(res)) Die("search");
            const auto& hits = std::get<0>(res);
            if (s == Strategy::Pre) worst = hits.empty() ? 0 : hits.back().second;
            int good = 0;
            for (const auto& h : hits) good += h.second <= worst;
            cells[s].recall += hits.empty() ? 1 : good / static_cast<double>(hits.size());
            cells[s].ms += ms.count();
            if (s == Strategy::Auto)
              ++ran[std::string(strategy_name(st.strategy)) + (st.fallback ? ">pre" : "")];
          }
        }
        std::printf("%-9s %-7s %4.0f%% |", deleted ? "half gone" : "full", kind.c_str(),
                    share * 100);
        for (Strategy s : kAll)
          std::printf(" %.3f %5.3f ms|", cells[s].recall / queries, cells[s].ms / queries);
        for (const auto& [name, count] : ran) std::printf(" %s %d", name.c_str(), count);
        const Cell &a = cells[Strategy::Auto], &p = cells[Strategy::Pre];
        if (a.recall / queries < 0.98 && a.ms > 0.8 * p.ms) {
          ++worse;
          std::printf("  <- WORSE THAN THE SCAN");
        }
        std::printf("\n");
      }
  }
  std::filesystem::remove_all(copy);
  if (!keep) std::filesystem::remove_all(dir);
  std::printf("%d cases where auto is clearly worse than the scan\n", worse);
  return worse > 0;
}
