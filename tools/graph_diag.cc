// graph_diag: build an HNSW index, print graph statistics and unfiltered recall vs brute force.
//
//   graph_diag --dataset sift100k [--data-dir data] [--M 16] [--efc 100] [--ef 10,50,100,200]
//              [--queries 1000] [--k 10] [--out results/<file>.json]
//              [--no-recall]   # profiling: skip brute-force ground truth (recall prints 0), no
//              JSON
//   graph_diag --synthetic 10000 --dim 32       # Gaussian data, no files needed
//   graph_diag ... --save-snapshot <dir>        # after the build: write <dir>/snap-<lsn>.bin
//                                               # (last_lsn 0), print file size + time
//   graph_diag --dataset sift1m --load-snapshot <file>   # no build: load, print load time and
//                                               # peak RSS (before queries are read), then recall
//
// Prints: build time, level histogram, mean / min / max degree per level (compare level 0 with
// hnswlib at the same M / efC), recall@k at each ef. Ground truth = exact brute force, in-process.
// Real datasets always write a results JSON (build time, peak RSS, degrees, recall per ef);
// synthetic runs only with --out.
#include <unistd.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "core/rng.h"
#include "distance/distance.h"
#include "index/brute_force.h"
#include "index/hnsw.h"
#include "io/vecs.h"
#include "storage/posix_env.h"
#include "storage/snapshot.h"

using namespace vecdb;

namespace {

[[noreturn]] void die(const std::string& m) {
  std::fprintf(stderr, "graph_diag: %s\n", m.c_str());
  std::exit(2);
}

struct Args {
  std::string dataset = "sift100k", data_dir = "data", out, save_snapshot, load_snapshot;
  size_t synthetic = 0, queries = 1000, k = 10;
  bool no_recall = false;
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
    } else if (k == "--no-recall") {
      a.no_recall = true;
    } else if (k == "--save-snapshot") {
      a.save_snapshot = val();
    } else if (k == "--load-snapshot") {
      a.load_snapshot = val();
    } else if (k == "--out") {
      a.out = val();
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
  if (d == "sift100k" || d == "gist100k") return 100000;
  if (d == "sift1m" || d == "gist1m") return 1000000;
  die("unknown dataset " + d);
}

// Raw files of a dataset: directory under data/, base and query file names, dimension.
struct RawFiles {
  const char* dir;
  const char* base;
  const char* query;
  uint32_t dim;
};
const RawFiles& raw_files(const std::string& d) {
  static constexpr RawFiles kSift = {"sift", "sift_base.fvecs", "sift_query.fvecs", 128};
  static constexpr RawFiles kGist = {"gist", "gist_base.fvecs", "gist_query.fvecs", 960};
  return d.rfind("gist", 0) == 0 ? kGist : kSift;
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

// Peak resident set size of this process in MiB (VmHWM), 0 if unknown (non-Linux).
double peak_rss_mib() {
  std::ifstream f("/proc/self/status");
  for (std::string line; std::getline(f, line);) {
    if (line.rfind("VmHWM:", 0) == 0) return std::stod(line.substr(6)) / 1024.0;
  }
  return 0;
}

struct LevelStat {
  size_t nodes;
  double mean_deg;
  size_t min_deg, max_deg;
};

struct EfPoint {
  size_t ef;
  double recall, qps, mean_dc;
};

double secs_since(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

}  // namespace

int main(int argc, char** argv) {
  const Args a = parse(argc, argv);
  const bool loading = !a.load_snapshot.empty();
  io::FloatVecs base, queries;
  std::string name;
  if (a.synthetic) {
    synthetic(a.synthetic, a.queries, a.dim, &base, &queries);
    name = "synthetic" + std::to_string(a.synthetic) + "x" + std::to_string(a.dim);
  } else {
    const size_t n = dataset_size(a.dataset);
    std::string err;
    const RawFiles& rf = raw_files(a.dataset);
    const std::string sift = a.data_dir + "/" + rf.dir + "/";
    if (!loading) {  // with --load-snapshot the vectors come from the snapshot
      if (!io::read_fvecs(sift + rf.base, &base, &err, n)) die(err);
      if (base.n < n) die("base file has fewer than " + std::to_string(n) + " vectors");
    }
    name = a.dataset;
  }
  const DistFn dist = l2_sq(detect_simd());
  HnswParams p;
  p.M = a.M;
  p.M0 = 2 * a.M;
  p.ef_construction = a.efc;

  std::unique_ptr<HnswIndex> owned;
  auto t0 = std::chrono::steady_clock::now();
  double build_s = 0, rss_mib = 0;
  if (loading) {
    auto env = NewPosixEnv();
    auto rd = SectionReader::open(env.get(), a.load_snapshot);
    if (is_error(rd)) die(std::get<Status>(rd).ToString());
    auto reader = std::get<SectionReader>(std::move(rd));
    auto idx = HnswIndex::load(reader, dist);
    if (is_error(idx)) die(std::get<Status>(idx).ToString());
    owned = std::get<std::unique_ptr<HnswIndex>>(std::move(idx));
    build_s = secs_since(t0);
    rss_mib = peak_rss_mib();  // measured before anything else is read: index (+ slack) only
    p = owned->params();
    base.n = owned->size();
    base.dim = owned->dim();
    std::printf("loaded %s: %.2f s, peak RSS %.0f MiB, file %.0f MiB\n", a.load_snapshot.c_str(),
                build_s, rss_mib, static_cast<double>(env->FileSize(a.load_snapshot)) / 1048576.0);
    std::printf("dataset=%s n=%zu dim=%u M=%u M0=%u efC=%u\n", name.c_str(), base.n, base.dim, p.M,
                p.M0, p.ef_construction);
  } else {
    std::printf("dataset=%s n=%zu dim=%u M=%u M0=%u efC=%u\n", name.c_str(), base.n, base.dim, p.M,
                p.M0, p.ef_construction);
    owned = std::make_unique<HnswIndex>(base.dim, p, dist, base.n);
    for (size_t i = 0; i < base.n; ++i) owned->insert(base.row(i));
    build_s = secs_since(t0);
    rss_mib = peak_rss_mib();  // data + index (+ allocator slack)
    std::printf("build: %.2f s (%.0f inserts/s), peak RSS %.0f MiB\n", build_s,
                static_cast<double>(base.n) / build_s, rss_mib);
  }
  HnswIndex& idx = *owned;
  if (!a.synthetic) {
    std::string err;
    if (!io::read_fvecs(
            a.data_dir + "/" + raw_files(a.dataset).dir + "/" + raw_files(a.dataset).query,
            &queries, &err, a.queries))
      die(err);
  }

  if (!a.save_snapshot.empty()) {
    auto env = NewPosixEnv();
    SectionWriter w;
    t0 = std::chrono::steady_clock::now();
    idx.save(w);
    Status s = w.commit(env.get(), a.save_snapshot, 0);
    if (!s.ok()) die(s.ToString());
    char fname[64];
    std::snprintf(fname, sizeof fname, "/snap-%020d.bin", 0);
    const std::string path = a.save_snapshot + fname;
    std::printf("saved %s: %.0f MiB in %.2f s\n", path.c_str(),
                static_cast<double>(env->FileSize(path)) / 1048576.0, secs_since(t0));
  }

  // Level histogram and degree statistics per level.
  const int top = idx.max_level();
  std::printf("entry_point=%u max_level=%d\n", idx.entry_point(), top);
  std::printf("%-5s %10s %9s %9s %5s %5s %7s\n", "level", "nodes", "share", "mean_deg", "min",
              "max", "cap");
  std::vector<LevelStat> lstats;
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
    lstats.push_back({nodes, static_cast<double>(sum) / static_cast<double>(nodes), mn, mx});
  }

  // Recall@k vs exact brute force.
  const size_t nq = std::min(a.queries, queries.n);
  // Ground truth runs over the index's own vectors (contiguous, same rows as the dataset), so a
  // loaded snapshot needs no base file.
  BruteForce bf(idx.size() ? idx.vector(0) : nullptr, idx.size(), idx.dim(), dist);
  auto all = [](NodeId) { return true; };
  t0 = std::chrono::steady_clock::now();
  std::vector<std::vector<Neighbor>> gt(nq);
  if (!a.no_recall) {
    for (size_t q = 0; q < nq; ++q) gt[q] = bf.search(queries.row(q), a.k, all);
    std::printf("ground truth: %zu queries, %.2f s\n", nq, secs_since(t0));
  }
  std::vector<EfPoint> pts;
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
    pts.push_back({ef, hit / static_cast<double>(nq * a.k), static_cast<double>(nq) / s,
                   static_cast<double>(st.dist_comps) / static_cast<double>(nq)});
    std::printf("ef=%-5zu recall@%zu=%.4f qps=%.0f mean_dc=%.0f\n", ef, a.k, pts.back().recall,
                pts.back().qps, pts.back().mean_dc);
  }
  if (a.no_recall || (a.synthetic && a.out.empty())) return 0;

  // Results JSON.
  const std::string commit = shell1("git rev-parse --short HEAD 2>/dev/null");
  const bool dirty = !shell1("git status --porcelain --untracked-files=no 2>/dev/null").empty();
  char host[256] = {0};
  gethostname(host, sizeof host - 1);
  char date[32];
  const std::time_t now = std::time(nullptr);
  std::strftime(date, sizeof date, "%Y-%m-%d", std::localtime(&now));
  std::string out = a.out;
  if (out.empty()) {
    out = "results/" + std::string(date) + "_" + (commit.empty() ? "nogit" : commit) + "_" + name +
          "_hnsw_M" + std::to_string(p.M) + "_efc" + std::to_string(p.ef_construction) + ".json";
  }
  std::ofstream f(out);
  if (!f) die("cannot write " + out + " (does results/ exist?)");
  f << "{\n  \"run\": {\"tool\": \"graph_diag\", \"date\": \"" << date << "\", \"commit\": \""
    << commit << "\", \"dirty\": " << (dirty ? "true" : "false") << ", \"host\": \"" << host
    << "\", \"build\": \"" << VECDB_BUILD_INFO << "\", \"simd\": \"scalar\"},\n";
  f << "  \"params\": {\"dataset\": \"" << name << "\", \"n\": " << base.n
    << ", \"dim\": " << base.dim << ", \"M\": " << p.M << ", \"M0\": " << p.M0
    << ", \"ef_construction\": " << p.ef_construction << ", \"queries\": " << nq
    << ", \"k\": " << a.k << ", \"selection\": \"heuristic\"},\n";
  char buf[256];
  std::snprintf(buf, sizeof buf, "  \"build\": {\"seconds\": %.3f, \"peak_rss_mib\": %.1f},\n",
                build_s, rss_mib);
  f << buf << "  \"levels\": [\n";
  for (size_t l = 0; l < lstats.size(); ++l) {
    std::snprintf(buf, sizeof buf,
                  "    {\"level\": %zu, \"nodes\": %zu, \"mean_deg\": %.4f, \"min\": %zu, "
                  "\"max\": %zu}%s\n",
                  l, lstats[l].nodes, lstats[l].mean_deg, lstats[l].min_deg, lstats[l].max_deg,
                  l + 1 < lstats.size() ? "," : "");
    f << buf;
  }
  f << "  ],\n  \"points\": [\n";
  for (size_t i = 0; i < pts.size(); ++i) {
    std::snprintf(buf, sizeof buf,
                  "    {\"ef\": %zu, \"recall\": %.6f, \"qps\": %.2f, \"mean_dc\": %.1f}%s\n",
                  pts[i].ef, pts[i].recall, pts[i].qps, pts[i].mean_dc,
                  i + 1 < pts.size() ? "," : "");
    f << buf;
  }
  f << "  ]\n}\n";
  std::printf("wrote %s\n", out.c_str());
  return 0;
}
