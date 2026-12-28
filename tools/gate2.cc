// gate2: Day 12 health check of the whole engine through the VecDB facade (no HNSW internals).
//
//   gate2 --dataset sift100k [--data-dir data] [--dir /tmp/gate2db] [--queries 200] [--ef-note]
//         [--sync none|every]
//
// Criteria (each prints PASS / FAIL; SKIP when the needed derived data is missing):
//   C1  filtered recall@10 vs exact ground truth (gt/indep_s<t>) per strategy and selectivity
//   C2  insert half, Checkpoint, insert the rest, close, reopen (snapshot + WAL tail):
//       results identical to before the close
//   C3  Remove 1% of the ids, results exclude them, and are identical after another reopen
//   C4  second Checkpoint + reopen: identical results (recovery from snapshot alone)
//   C5  repository checks: tools/vecdb_cli.cc, docs/adr/0002-scope.md (INFO only, no exit effect
//       unless --strict-docs)
// CI green / ASan / kill-and-reopen CLI test are not checkable here: see docs/GATES.md.
// Exit code 0 = all run criteria PASS, 1 = some FAIL, 2 = usage / I/O error.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "io/vecs.h"
#include "vecdb/db.h"

using namespace vecdb;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using Hits = std::vector<std::pair<VecId, float>>;

namespace {

[[noreturn]] void die(const std::string& m) {
  std::fprintf(stderr, "gate2: %s\n", m.c_str());
  std::exit(2);
}

double secs(Clock::time_point t0) {
  return std::chrono::duration<double>(Clock::now() - t0).count();
}

int g_fail = 0;
void report(bool ok, const std::string& name, const std::string& detail) {
  std::printf("[%s] %s%s%s\n", ok ? "PASS" : "FAIL", name.c_str(), detail.empty() ? "" : "  ",
              detail.c_str());
  if (!ok) ++g_fail;
}

std::unique_ptr<VecDB> open_db(const Options& o) {
  auto r = VecDB::Open(o);
  if (is_error(r)) die("Open: " + std::get<Status>(r).ToString());
  return std::get<std::unique_ptr<VecDB>>(std::move(r));
}

Hits search(VecDB& db, const float* q, const FilterExpr& f, Strategy s) {
  auto r = db.Search(std::span<const float>(q, 128), 10, f, s);
  if (is_error(r)) die("Search: " + std::get<Status>(r).ToString());
  return std::get<Hits>(std::move(r));
}

// indep regime: pass <=> sel < t, where sel is attribute 0.
FilterExpr indep_filter(uint32_t t) {
  if (t >= 1000) return True{};
  return Range{0, 0, t - 1};
}

struct StratSpec {
  const char* name;
  Strategy s;
  // minimum mean recall@10 required per t in {1, 10, 100, 500, 1000}; 0 = informational only
  double min_recall[5];
};

}  // namespace

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IOLBF, 0);  // line-buffered: progress shows up in logs live
  std::string dataset = "sift100k", data_dir = "data", dir = "/tmp/gate2db", sync = "none";
  size_t nq = 200;
  bool strict_docs = false;
  for (int i = 1; i < argc; ++i) {
    const std::string k = argv[i];
    if (k == "--strict-docs") {
      strict_docs = true;
      continue;
    }
    if (i + 1 >= argc) die("missing value for " + k);
    const std::string v = argv[++i];
    if (k == "--dataset")
      dataset = v;
    else if (k == "--data-dir")
      data_dir = v;
    else if (k == "--dir")
      dir = v;
    else if (k == "--queries")
      nq = std::stoul(v);
    else if (k == "--sync")
      sync = v;
    else
      die("unknown flag " + k);
  }
  size_t n;
  if (dataset == "sift10k")
    n = 10000;
  else if (dataset == "sift100k")
    n = 100000;
  else
    die("dataset must be sift10k or sift100k (1M is too slow for a gate)");
  if (sync != "every" && sync != "none") die("--sync must be every or none");

  io::FloatVecs base, queries;
  io::IntVecs attrs;
  std::string err;
  if (!io::read_fvecs(data_dir + "/sift/sift_base.fvecs", &base, &err, n)) die(err);
  if (!io::read_fvecs(data_dir + "/sift/sift_query.fvecs", &queries, &err, nq)) die(err);
  nq = queries.n;
  const std::string derived = data_dir + "/derived/" + dataset + "/";
  if (!fs::exists(derived + "attrs.ivecs"))
    die("missing " + derived + "attrs.ivecs (gen_attrs.py)");
  if (!io::read_ivecs(derived + "attrs.ivecs", &attrs, &err, n)) die(err);
  if (attrs.n != n || attrs.dim < 1) die("attrs.ivecs has the wrong shape");

  Options o;
  o.dir = dir;
  o.dim = base.dim;
  for (uint32_t a = 0; a < attrs.dim; ++a) o.schema.attrs.push_back("attr" + std::to_string(a));
  o.sync = sync == "every" ? SyncPolicy::EveryRecord : SyncPolicy::None;
  o.checkpoint_every = 0;  // the gate measures replay and explicit checkpoints
  fs::remove_all(dir);

  auto insert_range = [&](VecDB& db, size_t lo, size_t hi) {
    for (size_t i = lo; i < hi; ++i) {
      std::vector<AttrValue> av;
      for (uint32_t a = 0; a < attrs.dim; ++a)
        av.push_back({static_cast<AttrId>(a), static_cast<uint32_t>(attrs.row(i)[a])});
      Status s = db.Insert(i, std::span<const float>(base.row(i), base.dim), av);
      if (!s.ok()) die("Insert " + std::to_string(i) + ": " + s.ToString());
    }
  };
  auto snapshot_results = [&](VecDB& db, Strategy s) {
    std::vector<Hits> out;
    const uint32_t ts[] = {1000, 100, 10};
    for (size_t q = 0; q < nq; ++q)
      out.push_back(search(db, queries.row(q), indep_filter(ts[q % 3]), s));
    return out;
  };

  // ---- build with a checkpoint in the middle (C2 setup) ----
  std::vector<Hits> before;
  {
    auto db = open_db(o);
    auto t0 = Clock::now();
    insert_range(*db, 0, n / 2);
    Status s = db->Checkpoint();
    if (!s.ok()) die("Checkpoint: " + s.ToString());
    insert_range(*db, n / 2, n);
    std::printf("build %zu vectors with mid-checkpoint: %.1f s (sync=%s)\n", n, secs(t0),
                sync.c_str());

    // ---- C1: recall per strategy / selectivity ----
    const StratSpec specs[] = {
        {"auto", Strategy::Auto, {0.95, 0.95, 0.95, 0.95, 0.95}},
        {"pre", Strategy::Pre, {0.99, 0.99, 0.99, 0.99, 0.99}},
        {"post", Strategy::Post, {0, 0, 0, 0.90, 0.95}},
        {"strict", Strategy::TraverseStrict, {0, 0, 0, 0.90, 0.95}},
        {"permissive", Strategy::TraversePermissive, {0.90, 0.90, 0.90, 0.95, 0.95}},
    };
    const uint32_t ts[] = {1, 10, 100, 500, 1000};
    for (const auto& sp : specs) {
      for (int ti = 0; ti < 5; ++ti) {
        const uint32_t t = ts[ti];
        const std::string base_p = derived + "gt/indep_s" + std::to_string(t);
        io::IntVecs card;
        io::FloatVecs gtd;
        const std::string name = std::string("C1 recall ") + sp.name +
                                 " s=" + std::to_string(t / 10.0).substr(0, t < 10 ? 3 : 4) + "%";
        if (!io::read_ivecs(base_p + "_card.ivecs", &card, &err, nq) ||
            !io::read_fvecs(base_p + ".fvecs", &gtd, &err, nq)) {
          std::printf("[SKIP] %s  (missing %s)\n", name.c_str(), base_p.c_str());
          continue;
        }
        double sum = 0;
        for (size_t q = 0; q < nq; ++q) {
          const Hits h = search(*db, queries.row(q), indep_filter(t), sp.s);
          const size_t denom = std::min<size_t>(10, static_cast<size_t>(card.row(q)[0]));
          if (denom == 0) {
            sum += 1.0;
            continue;
          }
          const double thr = static_cast<double>(gtd.row(q)[denom - 1]);
          size_t hits = 0;
          for (size_t j = 0; j < h.size() && j < 10; ++j)
            if (static_cast<double>(h[j].second) <= thr) ++hits;
          sum += static_cast<double>(std::min(hits, denom)) / static_cast<double>(denom);
        }
        const double rec = sum / static_cast<double>(nq);
        char buf[96];
        std::snprintf(buf, sizeof buf, "recall=%.4f (min %.2f)", rec, sp.min_recall[ti]);
        if (sp.min_recall[ti] == 0)
          std::printf("[INFO] %s  %s\n", name.c_str(), buf);
        else
          report(rec >= sp.min_recall[ti], name, buf);
      }
    }
    before = snapshot_results(*db, Strategy::Auto);
  }  // closed: state = snapshot (half) + WAL tail (other half)

  // ---- C2: reopen via snapshot + WAL tail ----
  {
    auto t0 = Clock::now();
    auto db = open_db(o);
    const double open_s = secs(t0);
    const auto after = snapshot_results(*db, Strategy::Auto);
    size_t diff = 0;
    for (size_t q = 0; q < nq; ++q) diff += before[q] != after[q];
    char buf[96];
    std::snprintf(buf, sizeof buf, "open %.2f s, %zu/%zu queries differ", open_s, diff, nq);
    report(diff == 0, "C2 reopen after mid-checkpoint identical", buf);

    // ---- C3: deletes survive reopen ----
    const size_t ndel = n / 100;
    for (size_t i = 0; i < ndel; ++i) {
      Status s = db->Remove(i * 100 % n);
      if (!s.ok() && s.ToString().find("NotFound") == std::string::npos)
        die("Remove: " + s.ToString());
    }
    size_t leaked = 0;
    for (size_t q = 0; q < nq; ++q)
      for (auto& h : search(*db, queries.row(q), True{}, Strategy::Auto))
        leaked += h.first % 100 == 0 && h.first / 100 < ndel;
    report(leaked == 0, "C3a removed ids absent from results",
           std::to_string(leaked) + " leaked hits");
    before = snapshot_results(*db, Strategy::Auto);
  }
  {
    auto db = open_db(o);
    const auto after = snapshot_results(*db, Strategy::Auto);
    size_t diff = 0;
    for (size_t q = 0; q < nq; ++q) diff += before[q] != after[q];
    report(diff == 0, "C3b reopen after deletes identical", std::to_string(diff) + " differ");

    // ---- C4: checkpoint, reopen from snapshot alone ----
    Status s = db->Checkpoint();
    if (!s.ok()) die("Checkpoint: " + s.ToString());
  }
  {
    auto t0 = Clock::now();
    auto db = open_db(o);
    const double open_s = secs(t0);
    const auto after = snapshot_results(*db, Strategy::Auto);
    size_t diff = 0;
    for (size_t q = 0; q < nq; ++q) diff += before[q] != after[q];
    char buf[96];
    std::snprintf(buf, sizeof buf, "open %.2f s, %zu differ", open_s, diff);
    report(diff == 0, "C4 reopen from snapshot alone identical", buf);
  }

  // ---- C5: repository checks ----
  const bool cli = fs::exists("tools/vecdb_cli.cc"), adr = fs::exists("docs/adr/0002-scope.md");
  std::printf("[%s] C5a tools/vecdb_cli.cc present\n", cli ? "PASS" : "INFO");
  std::printf("[%s] C5b docs/adr/0002-scope.md present\n", adr ? "PASS" : "INFO");
  if (strict_docs && (!cli || !adr)) ++g_fail;
  std::printf(
      "Not checked here: CI green incl. ASan, 20 crash iterations, CLI kill-and-reopen "
      "test (see docs/GATES.md)\n");

  std::printf("Gate 2 (automated part): %s\n", g_fail == 0 ? "PASS" : "FAIL");
  return g_fail == 0 ? 0 : 1;
}
