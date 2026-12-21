// bench_threads: QPS vs thread count for HnswIndex::search (const, internal visited pool).
//
//   bench_threads --dataset sift100k [--data-dir data] [--M 16] [--efc 100] [--ef 100]
//                 [--threads 1,2,4,8] [--queries 1000] [--reps 5] [--k 10]
//                 [--load-snapshot <file>] [--out results/<file>.json]
//   bench_threads --synthetic 20000 --dim 32 ...     # no files needed
//
// For each T the same total work (queries x reps searches) is split into T contiguous slices, one
// per thread; threads start together on a barrier. Reports QPS, speedup vs the first T, efficiency
// (speedup / (T / T_first)) and p50 / p99 per-query latency.
//
// NUMA (clusters only; skip on a laptop): pin threads and memory to one socket, e.g.
//   numactl -H ; lscpu                      # find the cores of node 0
//   numactl --cpunodebind=0 --membind=0 build/release/bench_threads --threads 1,2,4,8,16 ...
//   taskset -c 0-15 build/release/bench_threads ...   # or pin to chosen cores
// Record the pinning in --note "numactl node0" so it lands in the results JSON.
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "core/rng.h"
#include "distance/distance.h"
#include "index/hnsw.h"
#include "io/vecs.h"
#include "storage/posix_env.h"
#include "storage/snapshot.h"

using namespace vecdb;

namespace {

[[noreturn]] void die(const std::string& m) {
  std::fprintf(stderr, "bench_threads: %s\n", m.c_str());
  std::exit(2);
}

struct Args {
  std::string dataset = "sift100k", data_dir = "data", out, load_snapshot, note;
  size_t synthetic = 0, queries = 1000, reps = 5, k = 10, ef = 100;
  uint32_t dim = 32, M = 16, efc = 100;
  std::vector<size_t> threads = {1, 2, 4, 8};
};

std::vector<size_t> parse_list(const std::string& s) {
  std::vector<size_t> v;
  std::stringstream ss(s);
  for (std::string t; std::getline(ss, t, ',');) {
    const size_t x = std::stoul(t);
    if (x == 0) die("thread count must be >= 1");
    v.push_back(x);
  }
  if (v.empty()) die("empty list");
  return v;
}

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
    } else if (k == "--ef") {
      a.ef = std::stoul(val());
    } else if (k == "--queries") {
      a.queries = std::stoul(val());
    } else if (k == "--reps") {
      a.reps = std::stoul(val());
    } else if (k == "--k") {
      a.k = std::stoul(val());
    } else if (k == "--threads") {
      a.threads = parse_list(val());
    } else if (k == "--load-snapshot") {
      a.load_snapshot = val();
    } else if (k == "--note") {
      a.note = val();
    } else if (k == "--out") {
      a.out = val();
    } else {
      die("unknown option " + k);
    }
  }
  if (a.queries == 0 || a.reps == 0) die("--queries and --reps must be >= 1");
  return a;
}

size_t dataset_size(const std::string& d) {
  if (d == "sift10k") return 10000;
  if (d == "sift100k") return 100000;
  if (d == "sift1m") return 1000000;
  die("unknown dataset " + d);
}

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

std::string shell1(const char* cmd) {
  std::string s;
  if (FILE* p = popen(cmd, "r")) {
    char buf[256];
    if (fgets(buf, sizeof buf, p)) s = buf;
    pclose(p);
  }
  while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
  return s;
}

double secs_since(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

double pct(const std::vector<double>& sorted, double p) {
  if (sorted.empty()) return 0;
  const size_t i = std::min(sorted.size() - 1, static_cast<size_t>(p * sorted.size()));
  return sorted[i];
}

struct Point {
  size_t threads;
  double qps, speedup, efficiency, p50_us, p99_us, wall_s;
};

}  // namespace

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IOLBF, 0);  // line-buffered: progress shows up in logs live
  const Args a = parse(argc, argv);
  const bool loading = !a.load_snapshot.empty();
  io::FloatVecs base, queries;
  std::string name;
  if (a.synthetic) {
    synthetic(a.synthetic, a.queries, a.dim, &base, &queries);
    name = "synthetic" + std::to_string(a.synthetic) + "x" + std::to_string(a.dim);
  } else {
    std::string err;
    const std::string sift = a.data_dir + "/sift/";
    if (!loading) {
      const size_t n = dataset_size(a.dataset);
      if (!io::read_fvecs(sift + "sift_base.fvecs", &base, &err, n)) die(err);
      if (base.n < n) die("base file has fewer than " + std::to_string(n) + " vectors");
    }
    if (!io::read_fvecs(sift + "sift_query.fvecs", &queries, &err, a.queries)) die(err);
    name = a.dataset;
  }
  if (queries.n == 0) die("no queries");

  const DistFn dist = l2_sq(detect_simd());
  HnswParams p;
  p.M = a.M;
  p.M0 = 2 * a.M;
  p.ef_construction = a.efc;
  std::unique_ptr<HnswIndex> owned;
  auto t0 = std::chrono::steady_clock::now();
  if (loading) {
    auto env = NewPosixEnv();
    auto rd = SectionReader::open(env.get(), a.load_snapshot);
    if (is_error(rd)) die(std::get<Status>(rd).ToString());
    auto reader = std::get<SectionReader>(std::move(rd));
    auto idx = HnswIndex::load(reader, dist);
    if (is_error(idx)) die(std::get<Status>(idx).ToString());
    owned = std::get<std::unique_ptr<HnswIndex>>(std::move(idx));
    p = owned->params();
    std::printf("loaded %s in %.2f s\n", a.load_snapshot.c_str(), secs_since(t0));
  } else {
    owned = std::make_unique<HnswIndex>(base.dim, p, dist, base.n);
    for (size_t i = 0; i < base.n; ++i) owned->insert(base.row(i));
    std::printf("built n=%zu in %.2f s\n", base.n, secs_since(t0));
  }
  const HnswIndex& idx = *owned;
  if (queries.dim != idx.dim()) die("query dim differs from index dim");
  const size_t nq = std::min(a.queries, queries.n);
  const size_t total = nq * a.reps;
  const unsigned hw = std::thread::hardware_concurrency();
  std::printf("dataset=%s n=%zu dim=%u M=%u efC=%u ef=%zu k=%zu queries=%zu x reps=%zu hw=%u\n",
              name.c_str(), idx.size(), idx.dim(), p.M, p.ef_construction, a.ef, a.k, nq, a.reps,
              hw);
  std::printf("%-8s %10s %8s %8s %9s %9s\n", "threads", "qps", "speedup", "effic", "p50_us",
              "p99_us");

  auto all = [](NodeId) { return true; };
  std::vector<Point> pts;
  for (size_t T : a.threads) {
    std::vector<std::vector<double>> lat(T);
    std::atomic<bool> go{false};
    std::atomic<size_t> ready{0};
    auto worker = [&](size_t t) {
      const size_t lo = total * t / T, hi = total * (t + 1) / T;
      lat[t].reserve(hi - lo);
      ready.fetch_add(1);
      while (!go.load(std::memory_order_acquire)) std::this_thread::yield();
      for (size_t i = lo; i < hi; ++i) {
        const auto q0 = std::chrono::steady_clock::now();
        auto r = idx.search(queries.row(i % nq), a.k, a.ef, all, FilterMode::Strict);
        lat[t].push_back(secs_since(q0) * 1e6);
        if (r.empty()) std::fputc('!', stderr);  // also keeps the result live
      }
    };
    std::vector<std::thread> ths;
    for (size_t t = 0; t < T; ++t) ths.emplace_back(worker, t);
    while (ready.load() < T) std::this_thread::yield();
    const auto w0 = std::chrono::steady_clock::now();
    go.store(true, std::memory_order_release);
    for (auto& th : ths) th.join();
    const double wall = secs_since(w0);
    std::vector<double> all_lat;
    for (auto& l : lat) all_lat.insert(all_lat.end(), l.begin(), l.end());
    std::sort(all_lat.begin(), all_lat.end());
    Point pt{};
    pt.threads = T;
    pt.wall_s = wall;
    pt.qps = static_cast<double>(total) / wall;
    pt.p50_us = pct(all_lat, 0.50);
    pt.p99_us = pct(all_lat, 0.99);
    const double base_qps = pts.empty() ? pt.qps : pts[0].qps;
    const double base_t =
        pts.empty() ? static_cast<double>(T) : static_cast<double>(pts[0].threads);
    pt.speedup = pt.qps / base_qps;
    pt.efficiency = pt.speedup / (static_cast<double>(T) / base_t);
    pts.push_back(pt);
    std::printf("%-8zu %10.0f %8.2f %8.2f %9.1f %9.1f\n", T, pt.qps, pt.speedup, pt.efficiency,
                pt.p50_us, pt.p99_us);
  }

  const std::string commit = shell1("git rev-parse --short HEAD 2>/dev/null");
  const bool dirty = !shell1("git status --porcelain --untracked-files=no 2>/dev/null").empty();
  char host[256] = {0};
  gethostname(host, sizeof host - 1);
  char date[32];
  const std::time_t now = std::time(nullptr);
  std::strftime(date, sizeof date, "%Y-%m-%d", std::localtime(&now));
  std::string out = a.out;
  if (out.empty()) {
    if (a.synthetic) return 0;
    out = "results/" + std::string(date) + "_" + (commit.empty() ? "nogit" : commit) + "_" + name +
          "_threads.json";
  }
  std::ofstream f(out);
  if (!f) die("cannot write " + out + " (does results/ exist?)");
  f << "{\n  \"run\": {\"tool\": \"bench_threads\", \"date\": \"" << date << "\", \"commit\": \""
    << commit << "\", \"dirty\": " << (dirty ? "true" : "false") << ", \"host\": \"" << host
    << "\", \"build\": \"" << VECDB_BUILD_INFO << "\", \"hw_threads\": " << hw << ", \"note\": \""
    << a.note << "\"},\n";
  f << "  \"params\": {\"dataset\": \"" << name << "\", \"n\": " << idx.size()
    << ", \"dim\": " << idx.dim() << ", \"M\": " << p.M
    << ", \"ef_construction\": " << p.ef_construction << ", \"ef\": " << a.ef << ", \"k\": " << a.k
    << ", \"queries\": " << nq << ", \"reps\": " << a.reps << "},\n  \"points\": [\n";
  char buf[320];
  for (size_t i = 0; i < pts.size(); ++i) {
    std::snprintf(buf, sizeof buf,
                  "    {\"threads\": %zu, \"qps\": %.2f, \"speedup\": %.3f, \"efficiency\": %.3f, "
                  "\"p50_us\": %.1f, \"p99_us\": %.1f, \"wall_s\": %.4f}%s\n",
                  pts[i].threads, pts[i].qps, pts[i].speedup, pts[i].efficiency, pts[i].p50_us,
                  pts[i].p99_us, pts[i].wall_s, i + 1 < pts.size() ? "," : "");
    f << buf;
  }
  f << "  ]\n}\n";
  std::printf("wrote %s\n", out.c_str());
  return 0;
}
