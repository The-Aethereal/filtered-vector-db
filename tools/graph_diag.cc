// graph_diag: build an HNSW index, print graph statistics and unfiltered recall vs brute force.
//
//   graph_diag --dataset sift100k [--data-dir data] [--M 16] [--efc 100] [--ef 10,50,100,200]
//              [--queries 1000] [--k 10] [--out results/<file>.json]
//              [--metric l2|ip|cosine]
//              [--no-recall]   # profiling: skip brute-force ground truth (recall prints 0), no
//              JSON
//   graph_diag --synthetic 10000 --dim 32       # Gaussian data, no files needed
//   graph_diag --components --regime indep|corr|anti --t 1,10,100,500,1000 [--queries 20]
//              [--M 16 --efc 200] [--out results/day09_components_<regime>.json]
//                 # percolation diagnostics on the passing-induced level-0 graph per (regime, t):
//                 # union-find components, d-bar, d-bar*s vs 1/d-bar, directed reachability (BFS
//                 # from the global entry and from each query's greedy-descent node). Needs
//                 # data/derived/<dataset>/{attrs,query_clusters,gt/*_nclusters}.ivecs. The
//                 # per-query regimes (corr, anti) average over the first Q queries (default 20).
//   graph_diag --synthetic 20000 --dim 32 --components --synthetic-filter-s 0.1,0.01,0.001
//                 # same, with a random deterministic passing set of fraction s (no data files)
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
#include "eval/filters.h"
#include "index/brute_force.h"
#include "index/graph_stats.h"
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
  bool no_recall = false, components = false, queries_set = false;
  std::string regime = "indep";
  std::vector<uint32_t> ts;
  std::vector<double> filter_s;
  Metric metric = Metric::L2;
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
      a.queries_set = true;
    } else if (k == "--components") {
      a.components = true;
    } else if (k == "--regime") {
      a.regime = val();
    } else if (k == "--t") {
      std::stringstream ss(val());
      for (std::string t; std::getline(ss, t, ',');) a.ts.push_back(std::stoul(t));
    } else if (k == "--synthetic-filter-s") {
      std::stringstream ss(val());
      for (std::string t; std::getline(ss, t, ',');) a.filter_s.push_back(std::stod(t));
    } else if (k == "--k") {
      a.k = std::stoul(val());
    } else if (k == "--metric") {
      const std::string m = val();
      if (m == "l2")
        a.metric = Metric::L2;
      else if (m == "ip")
        a.metric = Metric::InnerProduct;
      else if (m == "cosine")
        a.metric = Metric::Cosine;
      else
        die("--metric must be l2, ip or cosine");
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
  if (a.components) {
    if (!a.queries_set) a.queries = 20;
    if (a.synthetic) {
      if (a.filter_s.empty()) die("--components with --synthetic needs --synthetic-filter-s");
    } else {
      if (a.ts.empty()) die("--components needs --t");
      if (eval::parse_regime(a.regime) == eval::Regime::None)
        die("--regime must be indep|corr|anti");
    }
  }
  return a;
}

size_t dataset_size(const std::string& d) {
  if (d == "sift10k") return 10000;
  if (d == "sift100k" || d == "gist100k") return 100000;
  if (d == "sift1m" || d == "gist1m") return 1000000;
  if (d.rfind("custom:", 0) == 0) return std::stoul(d.substr(7));  // first N SIFT base vectors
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

struct CompRow {
  std::string regime;
  uint32_t t;
  double s, d_bar, inv_d_bar, d_bar_s, pass_deg, components, largest_frac, singletons, reach_global,
      reach_greedy;
};

std::vector<uint8_t> random_mask(size_t n, double s) {
  std::vector<uint8_t> m(n);
  for (size_t i = 0; i < n; ++i)
    m[i] = static_cast<double>(splitmix64(i ^ 0x9e3779b97f4a7c15ULL) >> 11) * 0x1p-53 < s ? 1 : 0;
  return m;
}

// One row per t (or per synthetic s): statistics averaged over the queries that define the mask
// (one mask for synthetic / indep, the first Q queries for corr / anti).
std::vector<CompRow> run_components(const Args& a, const HnswIndex& idx,
                                    const io::FloatVecs& queries, const std::string& dname) {
  const size_t n = idx.size(), nq = std::min(a.queries, queries.n);
  const double d_bar = mean_degree0(idx);
  const eval::Regime r = eval::parse_regime(a.regime);
  const bool per_query = !a.synthetic && r != eval::Regime::Indep;
  io::IntVecs attrs, qcl, ncl;
  std::string err;
  const std::string derived = a.data_dir + "/derived/" + dname + "/";
  if (!a.synthetic) {
    if (!io::read_ivecs(derived + "attrs.ivecs", &attrs, &err)) die(err);
    if (attrs.n != n) die("attrs.ivecs size != index size");
    if (per_query && !io::read_ivecs(derived + "query_clusters.ivecs", &qcl, &err, nq)) die(err);
  }
  std::vector<CompRow> rows;
  const size_t npts = a.synthetic ? a.filter_s.size() : a.ts.size();
  for (size_t pi = 0; pi < npts; ++pi) {
    const uint32_t t = a.synthetic ? 0 : a.ts[pi];
    if (per_query) {
      const std::string f =
          derived + "gt/" + a.regime + "_s" + std::to_string(t) + "_nclusters.ivecs";
      if (!io::read_ivecs(f, &ncl, &err, nq)) die(err);
    }
    CompRow row{
        a.synthetic ? "synthetic" : a.regime, t, 0, d_bar, 1.0 / d_bar, 0, 0, 0, 0, 0, 0, 0};
    const size_t nmask = per_query ? nq : 1;
    std::vector<uint8_t> mask;
    if (!per_query) {
      mask = a.synthetic ? random_mask(n, a.filter_s[pi])
                         : eval::build_mask(r, t, n, attrs, nullptr, 0, 0);
    }
    ComponentStats cs;
    for (size_t qi = 0; qi < nmask; ++qi) {
      if (per_query) mask = eval::build_mask(r, t, n, attrs, qcl.row(qi), qcl.dim, ncl.row(qi)[0]);
      if (qi == 0 || per_query) cs = passing_components(idx, mask);
      const double card = static_cast<double>(cs.passing);
      row.s += card / static_cast<double>(n);
      row.pass_deg += mean_passing_neighbors(idx, mask);
      row.components += static_cast<double>(cs.components);
      row.singletons += static_cast<double>(cs.singletons);
      if (cs.passing) {
        row.largest_frac += static_cast<double>(cs.largest) / card;
        row.reach_global +=
            static_cast<double>(reachable_passing(idx, mask, idx.entry_point())) / card;
      }
      // Greedy-descent entry: the per-query node for per-query masks, all queries otherwise.
      const size_t g0 = per_query ? qi : 0, g1 = per_query ? qi + 1 : nq;
      double acc = 0;
      for (size_t g = g0; g < g1 && cs.passing; ++g)
        acc +=
            static_cast<double>(reachable_passing(idx, mask, level0_entry(idx, queries.row(g)))) /
            card;
      row.reach_greedy += acc / static_cast<double>(g1 - g0 ? g1 - g0 : 1);
    }
    const double inv = 1.0 / static_cast<double>(nmask);
    for (double* x : {&row.s, &row.pass_deg, &row.components, &row.singletons, &row.largest_frac,
                      &row.reach_global, &row.reach_greedy})
      *x *= inv;
    row.d_bar_s = d_bar * row.s;
    rows.push_back(row);
  }
  return rows;
}

void print_components(const std::vector<CompRow>& rows, size_t nq) {
  std::printf("components (level-0 graph restricted to S; reach = fraction of S reached by BFS)\n");
  std::printf("  nq=%zu for greedy entry / per-query masks; d_bar=%.2f\n", nq,
              rows.empty() ? 0.0 : rows[0].d_bar);
  std::printf("%-9s %5s %9s %8s %8s %9s %9s %10s %9s %9s %9s\n", "regime", "t", "s", "1/d_bar",
              "d_bar*s", "pass_deg", "comps", "largest", "singleton", "reach_ep", "reach_gr");
  for (const auto& r : rows)
    std::printf("%-9s %5u %9.5f %8.4f %8.3f %9.3f %9.1f %10.4f %9.1f %9.4f %9.4f\n",
                r.regime.c_str(), r.t, r.s, r.inv_d_bar, r.d_bar_s, r.pass_deg, r.components,
                r.largest_frac, r.singletons, r.reach_global, r.reach_greedy);
}

void write_components_json(const Args& a, const HnswIndex& idx, const std::string& name,
                           const std::vector<CompRow>& rows, size_t nq) {
  const std::string commit = shell1("git rev-parse --short HEAD 2>/dev/null");
  std::ofstream f(a.out);
  if (!f) die("cannot write " + a.out + " (does the directory exist?)");
  const HnswParams& p = idx.params();
  f << "{\n  \"run\": {\"tool\": \"graph_diag --components\", \"commit\": \"" << commit
    << "\", \"build\": \"" << VECDB_BUILD_INFO << "\"},\n";
  f << "  \"params\": {\"dataset\": \"" << name << "\", \"n\": " << idx.size() << ", \"M\": " << p.M
    << ", \"M0\": " << p.M0 << ", \"ef_construction\": " << p.ef_construction
    << ", \"queries\": " << nq << ", \"regime\": \"" << (a.synthetic ? "synthetic" : a.regime)
    << "\"},\n  \"points\": [\n";
  char buf[512];
  for (size_t i = 0; i < rows.size(); ++i) {
    const auto& r = rows[i];
    std::snprintf(buf, sizeof buf,
                  "    {\"regime\": \"%s\", \"t\": %u, \"s\": %.6f, \"d_bar\": %.4f, "
                  "\"inv_d_bar\": %.5f, \"d_bar_s\": %.4f, \"pass_deg\": %.4f, "
                  "\"components\": %.2f, \"largest_frac\": %.5f, \"singletons\": %.2f, "
                  "\"reach_frac_entry\": %.5f, \"reach_frac\": %.5f}%s\n",
                  r.regime.c_str(), r.t, r.s, r.d_bar, r.inv_d_bar, r.d_bar_s, r.pass_deg,
                  r.components, r.largest_frac, r.singletons, r.reach_global, r.reach_greedy,
                  i + 1 < rows.size() ? "," : "");
    f << buf;
  }
  f << "  ]\n}\n";
  std::printf("wrote %s\n", a.out.c_str());
}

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
  const DistFn dist = dist_for(a.metric, detect_simd());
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

  if (a.components) {
    const auto rows = run_components(a, idx, queries, name);
    print_components(rows, std::min(a.queries, queries.n));
    if (!a.out.empty()) write_components_json(a, idx, name, rows, std::min(a.queries, queries.n));
    return 0;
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
    << "\", \"build\": \"" << VECDB_BUILD_INFO << "\", \"simd\": \"" << simd_name(detect_simd())
    << "\"},\n";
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
