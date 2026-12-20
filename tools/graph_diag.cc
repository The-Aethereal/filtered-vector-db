// graph_diag: build an HNSW index, print graph statistics and unfiltered recall vs brute force.
//
//   graph_diag --dataset sift100k [--data-dir data] [--M 16] [--efc 100] [--ef 10,50,100,200]
//              [--queries 1000] [--k 10]
//   graph_diag --synthetic 10000 --dim 32       # Gaussian data, no files needed
//
// Prints: build time, level histogram, mean / min / max degree per level (compare level 0 with
// hnswlib at the same M / efC), recall@k at each ef. Ground truth = exact brute force, in-process.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

#include "core/rng.h"
#include "distance/distance.h"
#include "index/brute_force.h"
#include "index/hnsw.h"
#include "io/vecs.h"

using namespace vecdb;

namespace {

[[noreturn]] void die(const std::string& m) {
  std::fprintf(stderr, "graph_diag: %s\n", m.c_str());
  std::exit(2);
}

struct Args {
  std::string dataset = "sift100k", data_dir = "data";
  size_t synthetic = 0, queries = 1000, k = 10;
  uint32_t dim = 32, M = 16, efc = 100;
  std::vector<size_t> efs = {10, 50, 100, 200};
};

Args parse(int argc, char** argv) {
  Args a;
  for (int i = 1; i < argc; ++i) {
    const std::string k = argv[i];
    auto val = [&]() -> std::string {
      if (i + 1 >= argc) die("missing value for " + k);
      return argv[++i];
    };
    if (k == "--dataset") {
      a.dataset = val();
    } else if (k == "--data-dir") {
      a.data_dir = val();
    } else if (k == "--synthetic") {
      a.synthetic = std::stoul(val());
    } else if (k == "--dim") {
      a.dim = static_cast<uint32_t>(std::stoul(val()));
    } else if (k == "--M") {
      a.M = static_cast<uint32_t>(std::stoul(val()));
    } else if (k == "--efc") {
      a.efc = static_cast<uint32_t>(std::stoul(val()));
    } else if (k == "--queries") {
      a.queries = std::stoul(val());
    } else if (k == "--k") {
      a.k = std::stoul(val());
    } else if (k == "--ef") {
      a.efs.clear();
      std::stringstream ss(val());
      for (std::string t; std::getline(ss, t, ',');) a.efs.push_back(std::stoul(t));
    } else {
      die("unknown option " + k);
    }
  }
  return a;
}

size_t dataset_size(const std::string& d) {
  if (d == "sift10k") return 10000;
  if (d == "sift100k") return 100000;
  if (d == "sift1m") return 1000000;
  die("unknown dataset " + d);
}

// One Gaussian blob (deterministic): base rows first, then query rows.
void synthetic(size_t n, size_t nq, uint32_t dim, io::FloatVecs* base, io::FloatVecs* q) {
  uint64_t s = 11;
  auto uni = [&] { return static_cast<double>((splitmix64(s++) >> 11) + 1) * 0x1p-53; };
  auto gauss = [&] {
    return static_cast<float>(std::sqrt(-2.0 * std::log(uni())) *
                              std::cos(6.283185307179586 * uni()));
  };
  base->dim = q->dim = dim;
  base->n = n;
  q->n = nq;
  base->data.resize(n * dim);
  q->data.resize(nq * dim);
  for (auto& x : base->data) x = gauss();
  for (auto& x : q->data) x = gauss();
}

double secs_since(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

}  // namespace

int main(int argc, char** argv) {
  const Args a = parse(argc, argv);
  io::FloatVecs base, queries;
  std::string name;
  if (a.synthetic) {
    synthetic(a.synthetic, a.queries, a.dim, &base, &queries);
    name = "synthetic" + std::to_string(a.synthetic) + "x" + std::to_string(a.dim);
  } else {
    const size_t n = dataset_size(a.dataset);
    std::string err;
    const std::string sift = a.data_dir + "/sift/";
    if (!io::read_fvecs(sift + "sift_base.fvecs", &base, &err, n)) die(err);
    if (!io::read_fvecs(sift + "sift_query.fvecs", &queries, &err, a.queries)) die(err);
    if (base.n < n) die("base file has fewer than " + std::to_string(n) + " vectors");
    name = a.dataset;
  }
  const DistFn dist = l2_sq(detect_simd());
  HnswParams p;
  p.M = a.M;
  p.M0 = 2 * a.M;
  p.ef_construction = a.efc;
  std::printf("dataset=%s n=%zu dim=%u M=%u M0=%u efC=%u\n", name.c_str(), base.n, base.dim, p.M,
              p.M0, p.ef_construction);

  auto t0 = std::chrono::steady_clock::now();
  HnswIndex idx(base.dim, p, dist, base.n);
  for (size_t i = 0; i < base.n; ++i) idx.insert(base.row(i));
  const double build_s = secs_since(t0);
  std::printf("build: %.2f s (%.0f inserts/s)\n", build_s, static_cast<double>(base.n) / build_s);

  // Level histogram and degree statistics per level.
  const int top = idx.max_level();
  std::printf("entry_point=%u max_level=%d\n", idx.entry_point(), top);
  std::printf("%-5s %10s %9s %9s %5s %5s %7s\n", "level", "nodes", "share", "mean_deg", "min",
              "max", "cap");
  for (int l = 0; l <= top; ++l) {
    size_t nodes = 0, sum = 0, mn = SIZE_MAX, mx = 0;
    for (size_t i = 0; i < idx.size(); ++i) {
      const auto id = static_cast<NodeId>(i);
      if (idx.level(id) < l) continue;
      const size_t d = idx.neighbors(id, l).size();
      ++nodes;
      sum += d;
      mn = std::min(mn, d);
      mx = std::max(mx, d);
    }
    std::printf("%-5d %10zu %9.5f %9.2f %5zu %5zu %7u\n", l, nodes,
                static_cast<double>(nodes) / static_cast<double>(idx.size()),
                static_cast<double>(sum) / static_cast<double>(nodes), mn, mx, idx.max_degree(l));
  }

  // Recall@k vs exact brute force.
  const size_t nq = std::min(a.queries, queries.n);
  BruteForce bf(base.data.data(), base.n, base.dim, dist);
  auto all = [](NodeId) { return true; };
  t0 = std::chrono::steady_clock::now();
  std::vector<std::vector<Neighbor>> gt(nq);
  for (size_t q = 0; q < nq; ++q) gt[q] = bf.search(queries.row(q), a.k, all);
  std::printf("ground truth: %zu queries, %.2f s\n", nq, secs_since(t0));
  for (size_t ef : a.efs) {
    double hit = 0;
    SearchStats st;
    t0 = std::chrono::steady_clock::now();
    std::vector<std::vector<Neighbor>> res(nq);
    for (size_t q = 0; q < nq; ++q)
      res[q] = idx.search(queries.row(q), a.k, ef, all, FilterMode::Strict, &st);
    const double s = secs_since(t0);
    for (size_t q = 0; q < nq; ++q) {
      for (const auto& g : gt[q]) {
        for (const auto& r : res[q]) hit += (r.id == g.id);
      }
    }
    std::printf("ef=%-5zu recall@%zu=%.4f qps=%.0f mean_dc=%.0f\n", ef, a.k,
                hit / static_cast<double>(nq * a.k), static_cast<double>(nq) / s,
                static_cast<double>(st.dist_comps) / static_cast<double>(nq));
  }
  return 0;
}
