// bench_filtered: run a search strategy over a dataset + filter, report recall / QPS / DCs as JSON.
// Strategies: brute (default; Gate 0), pre, post, strict, permissive (Day 8). Auto comes later.
//
//   bench_filtered --dataset sift100k --regime indep --t 10 --queries 1000   (--t 1,10,100: one
//   HNSW build serves all points)
//   bench_filtered --dataset sift1m --regime official --queries 1000      # vs
//   sift_groundtruth.ivecs bench_filtered --dataset sift100k --gate0                             #
//   Gate 0: C++ == Python GT
//   --regime indep,corr --t 1,10 --ef 50,100,200 --reps 3 --warmup: all (regime,t,ef) points from
//   ONE index (built, or --load-snapshot FILE from graph_diag/--save-snapshot DIR).
// Options: --data-dir data  --k 10  --strategy brute|pre|post|strict|permissive|auto  --out
// <file>.json
//          --M 16 --efc 200 --ef 100   (HNSW build / search parameters for the graph strategies)
#include <unistd.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "distance/distance.h"
#include "eval/filters.h"
#include "eval/recall.h"
#include "index/brute_force.h"
#include "index/hnsw.h"
#include "io/vecs.h"
#include "query/strategies.h"
#include "storage/posix_env.h"
#include "storage/snapshot.h"

using namespace vecdb;

namespace {

struct Args {
  std::string dataset = "sift100k", data_dir = "data", regime = "none", strategy = "brute", out;
  std::vector<uint32_t> ts = {1000};
  std::vector<std::string> regimes;  // from --regime (comma list); regime = first
  std::vector<size_t> efs = {100};
  std::string load_snapshot, save_snapshot;
  size_t reps = 1;
  bool warmup = false;
  uint32_t M = 16, efc = 200;
  size_t ef = 100;
  size_t queries = 1000, k = 10;
  bool gate0 = false;
};

[[noreturn]] void die(const std::string& m) {
  std::fprintf(stderr, "bench_filtered: %s\n", m.c_str());
  std::exit(2);
}

std::optional<Strategy> strategy_of(const std::string& s) {
  if (s == "pre") return Strategy::Pre;
  if (s == "post") return Strategy::Post;
  if (s == "strict") return Strategy::TraverseStrict;
  if (s == "permissive") return Strategy::TraversePermissive;
  if (s == "auto") return Strategy::Auto;
  return std::nullopt;
}

std::vector<std::string> split(const std::string& s) {
  std::vector<std::string> v;
  std::stringstream ss(s);
  for (std::string t; std::getline(ss, t, ',');)
    if (!t.empty()) v.push_back(t);
  return v;
}

Args parse(int argc, char** argv) {
  Args a;
  for (int i = 1; i < argc; ++i) {
    std::string k = argv[i];
    auto val = [&]() -> std::string {
      if (i + 1 >= argc) die("missing value for " + k);
      return argv[++i];
    };
    if (k == "--dataset")
      a.dataset = val();
    else if (k == "--data-dir")
      a.data_dir = val();
    else if (k == "--regime") {
      a.regimes = split(val());
      a.regime = a.regimes.empty() ? "none" : a.regimes[0];
    } else if (k == "--strategy")
      a.strategy = val();
    else if (k == "--out")
      a.out = val();
    else if (k == "--t") {
      a.ts.clear();
      std::stringstream ss(val());
      for (std::string t; std::getline(ss, t, ',');)
        a.ts.push_back(static_cast<uint32_t>(std::stoul(t)));
    } else if (k == "--queries")
      a.queries = std::stoul(val());
    else if (k == "--k")
      a.k = std::stoul(val());
    else if (k == "--M")
      a.M = static_cast<uint32_t>(std::stoul(val()));
    else if (k == "--efc")
      a.efc = static_cast<uint32_t>(std::stoul(val()));
    else if (k == "--ef") {
      a.efs.clear();
      for (const auto& e : split(val())) a.efs.push_back(std::stoul(e));
      if (a.efs.empty()) die("--ef needs a value");
      a.ef = a.efs[0];
    } else if (k == "--reps")
      a.reps = std::max<size_t>(1, std::stoul(val()));
    else if (k == "--warmup")
      a.warmup = true;
    else if (k == "--load-snapshot")
      a.load_snapshot = val();
    else if (k == "--save-snapshot")
      a.save_snapshot = val();
    else if (k == "--metric") {
      if (val() != "l2")
        die("--metric: only l2 is supported (the derived ground-truth files are squared-L2)");
    } else if (k == "--gate0")
      a.gate0 = true;
    else
      die("unknown option " + k);
  }

  if (a.regimes.empty()) a.regimes = {a.regime};
  if (a.strategy == "brute") a.efs = {a.ef};  // ef is irrelevant to brute force
  if (a.gate0 && a.strategy != "brute") die("--gate0 only works with --strategy brute");
  if (a.strategy != "brute" && !strategy_of(a.strategy))
    die("--strategy must be brute, pre, post, strict, permissive or auto");
  return a;
}

// Raw-file family of a dataset: directory under data/, base and query files, dimension.
struct RawFiles {
  const char* dir;
  const char* base;
  const char* query;
  const char* gt;
  uint32_t dim;
};
constexpr RawFiles kSift = {"sift", "sift_base.fvecs", "sift_query.fvecs", "sift_groundtruth.ivecs",
                            128};
constexpr RawFiles kGist = {"gist", "gist_base.fvecs", "gist_query.fvecs", "gist_groundtruth.ivecs",
                            960};

const RawFiles& raw_files(const std::string& d) { return d.rfind("gist", 0) == 0 ? kGist : kSift; }

// "sift10k" | "sift100k" | "sift1m" | "gist100k" | "gist1m" | "custom:<N>" -> (N, derived dir name)
std::pair<size_t, std::string> dataset_size(const std::string& d) {
  if (d == "sift10k") return {10000, d};
  if (d == "sift100k" || d == "gist100k") return {100000, d};
  if (d == "sift1m" || d == "gist1m") return {1000000, d};
  if (d.rfind("custom:", 0) == 0) return {std::stoul(d.substr(7)), "custom" + d.substr(7)};
  die("unknown dataset " + d);
}

template <class T>
void load(const std::string& path, io::VecArray<T>* out, size_t max_n = SIZE_MAX) {
  std::string err;
  bool ok;
  if constexpr (std::is_same_v<T, float>)
    ok = io::read_fvecs(path, out, &err, max_n);
  else
    ok = io::read_ivecs(path, out, &err, max_n);
  if (!ok) die(err);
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

std::string json_escape(const std::string& s) {
  std::string o;
  for (char c : s) o += (c == '"' || c == '\\') ? std::string("\\") + c : std::string(1, c);
  return o;
}

// Peak resident set size of this process in MiB (VmHWM), 0 if unknown.
double peak_rss_mib() {
  std::ifstream f("/proc/self/status");
  for (std::string line; std::getline(f, line);)
    if (line.rfind("VmHWM:", 0) == 0) return std::stod(line.substr(6)) / 1024.0;
  return 0;
}

struct BuildInfo {
  const char* source = "none";  // "build" | "snapshot" | "none"
  double seconds = 0, rss_mib = 0;
};

struct Point {
  std::string regime;
  uint32_t t;
  size_t ef = 0, rep = 0;
  double recall, qps, mean_dc, mean_card, budget_hit_rate = 0, fallback_rate = 0;
  double filter_ms = 0;  // mean per-query mask -> bitmap conversion time (NOT included in qps)
  size_t invalid_ids = 0, duplicate_ids = 0, short_results = 0;  // summed over queries
};

struct Data {
  io::FloatVecs base, queries;
  io::IntVecs attrs, query_clusters;
  std::string derived;
};

// Runs one (regime, t) point. gt_ids/gt_dist/card/ncl come from the Python GT files (or official
// GT).
Point run_point(const Args& a, const Data& d, const HnswIndex* hnsw, eval::Regime r, uint32_t t,
                const io::IntVecs* ncl, const io::FloatVecs& gt_dist, const io::IntVecs* gt_card,
                bool* exact) {
  BruteForce bf(d.base.data.data(), d.base.n, d.base.dim, l2_sq(detect_simd()));
  const size_t nq = std::min(a.queries, d.queries.n);
  double rsum = 0, card_sum = 0;
  SearchStats st;
  const auto strat = strategy_of(a.strategy);
  size_t budget_hits = 0, fallbacks = 0;
  size_t invalid = 0, dup = 0, shorts = 0;
  double secs = 0, filter_secs = 0;
  *exact = true;
  for (size_t qi = 0; qi < nq; ++qi) {
    const int32_t nc = ncl ? ncl->row(qi)[0] : 0;
    const int32_t* qc = d.query_clusters.n ? d.query_clusters.row(qi) : nullptr;
    auto mask = eval::build_mask(r, t, d.base.n, d.attrs, qc, d.query_clusters.dim, nc);
    size_t card = 0;
    for (uint8_t m : mask) card += m;
    card_sum += static_cast<double>(card);
    if (gt_card && static_cast<size_t>(gt_card->row(qi)[0]) != card) {
      std::fprintf(stderr, "query %zu: |S| C++ %zu != GT %d\n", qi, card, gt_card->row(qi)[0]);
      *exact = false;
    }
    std::vector<Neighbor> res;
    roaring::Roaring S;  // the per-query filter as a bitmap (timed separately: filter_ms)
    if (strat) {
      auto tf = std::chrono::steady_clock::now();
      for (size_t i = 0; i < mask.size(); ++i)
        if (mask[i]) S.add(static_cast<uint32_t>(i));
      filter_secs += std::chrono::duration<double>(std::chrono::steady_clock::now() - tf).count();
    }
    auto t0 = std::chrono::steady_clock::now();
    if (strat) {
      SearchStats one;
      res = search_filtered(*strat, *hnsw, d.queries.row(qi), a.k, a.ef, S, &one);
      st.dist_comps += one.dist_comps;
      budget_hits += one.budget_hit;
      fallbacks += one.fallback;
    } else {
      res = bf.search(d.queries.row(qi), a.k, [&](NodeId id) { return mask[id] != 0; }, &st);
    }
    secs += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const auto chk = eval::check_results(res, gt_dist.row(qi), a.k, card, mask);
    invalid += chk.invalid_ids;
    dup += chk.duplicate_ids;
    shorts += chk.short_results;
    rsum += chk.recall;
    if (chk.recall < 1.0 || chk.invalid_ids || chk.duplicate_ids || chk.short_results)
      *exact = false;
  }
  return {a.regime == "official" ? "official"
                                 : (r == eval::Regime::Indep  ? "indep"
                                    : r == eval::Regime::Corr ? "corr"
                                    : r == eval::Regime::Anti ? "anti"
                                                              : "none"),
          t,
          a.ef,
          0,
          rsum / nq,
          nq / secs,
          static_cast<double>(st.dist_comps) / nq,
          card_sum / nq,
          static_cast<double>(budget_hits) / nq,
          static_cast<double>(fallbacks) / nq,
          1000.0 * filter_secs / static_cast<double>(nq),
          invalid,
          dup,
          shorts};
}

void warn_checks(const Point& p) {
  if (p.invalid_ids || p.duplicate_ids || p.short_results)
    std::fprintf(stderr,
                 "WARNING: %s t=%u: invalid_ids=%zu duplicate_ids=%zu short_results=%zu "
                 "(results violate the filter / distinctness / count)\n",
                 p.regime.c_str(), p.t, p.invalid_ids, p.duplicate_ids, p.short_results);
}

void write_json(const Args& a, const Data& d, const std::vector<Point>& pts, const BuildInfo& bi) {
  const std::string commit = shell1("git rev-parse --short HEAD 2>/dev/null");
  const bool dirty = !shell1("git status --porcelain --untracked-files=no 2>/dev/null").empty();
  char host[256] = {0};
  gethostname(host, sizeof host - 1);
  const std::string cpu = shell1("grep -m1 'model name' /proc/cpuinfo | cut -d: -f2");
  char date[32];
  std::time_t now = std::time(nullptr);
  std::strftime(date, sizeof date, "%Y-%m-%d", std::localtime(&now));
  std::string out = a.out;
  if (out.empty())
    out = "results/" + std::string(date) + "_" + (commit.empty() ? "nogit" : commit) + "_" +
          a.dataset + "_" + (a.gate0 ? std::string("gate0") : a.regime) + ".json";
  std::ofstream f(out);
  if (!f) die("cannot write " + out + " (does results/ exist?)");
  f << "{\n  \"run\": {\"date\": \"" << date << "\", \"commit\": \"" << commit
    << "\", \"dirty\": " << (dirty ? "true" : "false") << ", \"host\": \"" << json_escape(host)
    << "\", \"cpu\": \"" << json_escape(cpu) << "\", \"build\": \"" << VECDB_BUILD_INFO
    << "\", \"simd\": \"" << simd_name(detect_simd()) << "\"},\n";
  f << "  \"params\": {\"dataset\": \"" << a.dataset << "\", \"n\": " << d.base.n
    << ", \"dim\": " << d.base.dim << ", \"queries\": " << std::min(a.queries, d.queries.n)
    << ", \"k\": " << a.k << ", \"strategy\": \"" << a.strategy << "\", \"M\": " << a.M
    << ", \"efc\": " << a.efc << ", \"ef\": " << a.efs[0] << ", \"reps\": " << a.reps
    << ", \"warmup\": " << (a.warmup ? "true" : "false") << "},\n";
  char bl[256];
  std::snprintf(bl, sizeof bl,
                "  \"build\": {\"source\": \"%s\", \"seconds\": %.3f, \"peak_rss_mib\": %.1f, "
                "\"final_peak_rss_mib\": %.1f},\n",
                bi.source, bi.seconds, bi.rss_mib, peak_rss_mib());
  f << bl << "  \"points\": [\n";
  for (size_t i = 0; i < pts.size(); ++i) {
    const auto& p = pts[i];
    char line[512];
    std::snprintf(line, sizeof line,
                  "    {\"regime\": \"%s\", \"t\": %u, \"ef\": %zu, \"rep\": %zu, \"recall\": "
                  "%.6f, \"qps\": %.2f, "
                  "\"mean_dc\": %.1f, \"mean_card\": %.1f, \"budget_hit_rate\": %.4f, "
                  "\"fallback_rate\": %.4f, \"filter_ms\": %.4f, \"invalid_ids\": %zu, "
                  "\"duplicate_ids\": %zu, \"short_results\": %zu}%s\n",
                  p.regime.c_str(), p.t, p.ef, p.rep, p.recall, p.qps, p.mean_dc, p.mean_card,
                  p.budget_hit_rate, p.fallback_rate, p.filter_ms, p.invalid_ids, p.duplicate_ids,
                  p.short_results, i + 1 < pts.size() ? "," : "");
    f << line;
  }
  f << "  ]\n}\n";
  std::printf("wrote %s\n", out.c_str());
}

}  // namespace

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IOLBF, 0);  // line-buffered: progress shows up in logs live
  Args a = parse(argc, argv);
  auto [n, dname] = dataset_size(a.dataset);
  Data d;
  const RawFiles& rf = raw_files(a.dataset);
  const std::string sift = a.data_dir + "/" + rf.dir + "/";
  d.derived = a.data_dir + "/derived/" + dname + "/";
  load(sift + rf.base, &d.base, n);
  load(sift + rf.query, &d.queries, a.queries);
  if (d.base.dim != rf.dim)
    die("base file dim " + std::to_string(d.base.dim) + " != expected " + std::to_string(rf.dim));
  if (d.base.n < n) die("base file has fewer than " + std::to_string(n) + " vectors");

  std::vector<Point> pts;
  if (a.regime == "official" && !a.gate0) {
    if (n != 1000000)
      die("--regime official needs --dataset sift1m or gist1m (official GT is for the full 1M)");
    io::IntVecs gt;
    load(sift + rf.gt, &gt, a.queries);
    io::FloatVecs gd;  // exact distances of the official top-k, computed here
    gd.dim = static_cast<uint32_t>(a.k);
    gd.n = gt.n;
    gd.data.resize(gt.n * a.k);
    for (size_t q = 0; q < gt.n; ++q)
      for (size_t j = 0; j < a.k; ++j)
        gd.data[q * a.k + j] = l2_sq_scalar(
            d.queries.row(q), d.base.row(static_cast<size_t>(gt.row(q)[j])), d.base.dim);
    bool exact;
    pts.push_back(run_point(a, d, nullptr, eval::Regime::None, 1000, nullptr, gd, nullptr, &exact));
    warn_checks(pts[0]);
    std::printf("official GT match (recall@%zu, ties by distance): %.4f  %s\n", a.k, pts[0].recall,
                pts[0].recall >= 0.999 ? "PASS (>= 0.999)" : "FAIL");
    write_json(a, d, pts, BuildInfo{});
    return pts[0].recall >= 0.999 ? 0 : 1;
  }

  load(d.derived + "attrs.ivecs", &d.attrs);
  if (d.attrs.n != d.base.n) die("attrs.ivecs size != base size");
  std::vector<std::pair<std::string, uint32_t>> todo;
  if (a.gate0) {
    a.queries = std::min<size_t>(a.queries, 100);
    for (const char* r : {"indep", "corr", "anti"})
      for (uint32_t t : {1u, 10u, 100u, 500u, 1000u}) todo.push_back({r, t});
  } else {
    for (const auto& r : a.regimes)
      for (uint32_t t : a.ts) todo.push_back({r, t});
  }
  std::unique_ptr<HnswIndex> hnsw;
  BuildInfo bi;
  if (strategy_of(a.strategy)) {
    const DistFn dist = l2_sq(detect_simd());
    auto tb = std::chrono::steady_clock::now();
    if (!a.load_snapshot.empty()) {
      auto env = NewPosixEnv();
      auto rd = SectionReader::open(env.get(), a.load_snapshot);
      if (is_error(rd)) die(std::get<Status>(rd).ToString());
      auto reader = std::get<SectionReader>(std::move(rd));
      auto idx = HnswIndex::load(reader, dist);
      if (is_error(idx)) die(std::get<Status>(idx).ToString());
      hnsw = std::get<std::unique_ptr<HnswIndex>>(std::move(idx));
      if (hnsw->size() != d.base.n || hnsw->dim() != d.base.dim)
        die("snapshot size/dim does not match --dataset");
      bi.source = "snapshot";
      bi.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - tb).count();
      std::printf("loaded %s in %.2fs (M=%u efc=%u from snapshot)\n", a.load_snapshot.c_str(),
                  bi.seconds, hnsw->params().M, hnsw->params().ef_construction);
      a.M = hnsw->params().M;
      a.efc = hnsw->params().ef_construction;
    } else {
      HnswParams hp;
      hp.M = a.M;
      hp.M0 = 2 * a.M;
      hp.ef_construction = a.efc;
      hnsw = std::make_unique<HnswIndex>(d.base.dim, hp, dist, d.base.n);
      for (size_t i = 0; i < d.base.n; ++i) hnsw->insert(d.base.row(i));
      bi.source = "build";
      bi.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - tb).count();
      std::printf("built HNSW (M=%u efc=%u) in %.1fs\n", a.M, a.efc, bi.seconds);
    }
    bi.rss_mib = peak_rss_mib();
    if (!a.save_snapshot.empty()) {
      auto env = NewPosixEnv();
      SectionWriter w;
      hnsw->save(w);
      Status st = w.commit(env.get(), a.save_snapshot, 0);
      if (!st.ok()) die(st.ToString());
      std::printf("saved snapshot to %s\n", a.save_snapshot.c_str());
    }
  }
  bool all_exact = true;
  for (auto& [rname, t] : todo) {
    const auto r = eval::parse_regime(rname);
    if (r == eval::Regime::None) die("unknown regime " + rname);
    const std::string base = d.derived + "gt/" + rname + "_s" + std::to_string(t);
    io::FloatVecs gd;
    io::IntVecs card, ncl;
    load(base + ".fvecs", &gd, a.queries);
    load(base + "_card.ivecs", &card, a.queries);
    if (r != eval::Regime::Indep) {
      if (d.query_clusters.n == 0)
        load(d.derived + "query_clusters.ivecs", &d.query_clusters, a.queries);
      load(base + "_nclusters.ivecs", &ncl, a.queries);
    }
    Args ar = a;
    ar.regime = rname;
    const io::IntVecs* ncl_p = r == eval::Regime::Indep ? nullptr : &ncl;
    for (size_t ef : a.efs) {
      ar.ef = ef;
      bool exact;
      if (a.warmup) run_point(ar, d, hnsw.get(), r, t, ncl_p, gd, &card, &exact);  // discarded
      for (size_t rep = 0; rep < a.reps; ++rep) {
        pts.push_back(run_point(ar, d, hnsw.get(), r, t, ncl_p, gd, &card, &exact));
        pts.back().rep = rep;
        all_exact = all_exact && exact;
        warn_checks(pts.back());
        std::printf(
            "%-5s t=%-4u ef=%-4zu rep=%zu recall=%.4f qps=%.1f mean|S|=%.0f budget_hit=%.2f "
            "fallback=%.2f %s\n",
            rname.c_str(), t, ef, rep, pts.back().recall, pts.back().qps, pts.back().mean_card,
            pts.back().budget_hit_rate, pts.back().fallback_rate,
            exact || a.strategy != "brute" ? "" : "<-- MISMATCH");
      }
    }
  }
  if (a.gate0)
    std::printf("Gate 0: %s\n", all_exact ? "PASS (C++ brute force == Python GT)" : "FAIL");
  write_json(a, d, pts, bi);
  return all_exact || !a.gate0 ? 0 : 1;
}
