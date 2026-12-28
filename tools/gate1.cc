// gate1: Day 7 durability gate. Insert N vectors through VecDB (WAL only), destroy the DB without
// a checkpoint, reopen (replay), and check that queries return identical ids in identical order.
//
//   gate1 --dataset sift100k [--data-dir data] [--dir /tmp/gate1db] [--queries 1000]
//         [--sync every|none]
// Exit code 0 = PASS, 1 = FAIL, 2 = usage / I/O error.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "io/vecs.h"
#include "vecdb/db.h"

using namespace vecdb;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

[[noreturn]] void die(const std::string& m) {
  std::fprintf(stderr, "gate1: %s\n", m.c_str());
  std::exit(2);
}

double secs(Clock::time_point t0) {
  return std::chrono::duration<double>(Clock::now() - t0).count();
}

std::unique_ptr<VecDB> open_db(const Options& o) {
  auto r = VecDB::Open(o);
  if (is_error(r)) die("Open: " + std::get<Status>(r).ToString());
  return std::get<std::unique_ptr<VecDB>>(std::move(r));
}

using Hits = std::vector<std::pair<VecId, float>>;

std::vector<Hits> run_queries(VecDB& db, const io::FloatVecs& qs, size_t nq) {
  std::vector<Hits> out;
  for (size_t q = 0; q < nq; ++q) {
    auto r = db.Search(std::span<const float>(qs.row(q), qs.dim), 10, True{});
    if (is_error(r)) die("Search: " + std::get<Status>(r).ToString());
    out.push_back(std::get<Hits>(std::move(r)));
  }
  return out;
}

}  // namespace

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IOLBF, 0);  // line-buffered: progress shows up in logs live
  std::string dataset = "sift100k", data_dir = "data", dir = "/tmp/gate1db", sync = "every";
  size_t nq = 1000;
  for (int i = 1; i < argc; ++i) {
    const std::string k = argv[i];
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
  else if (dataset == "sift100k" || dataset == "gist100k")
    n = 100000;
  else if (dataset == "sift1m" || dataset == "gist1m")
    n = 1000000;
  else
    die("unknown dataset " + dataset);
  if (sync != "every" && sync != "none") die("--sync must be every or none");

  io::FloatVecs base, queries;
  io::IntVecs attrs;
  std::string err;
  const std::string fam = dataset.rfind("gist", 0) == 0 ? "gist" : "sift";
  if (!io::read_fvecs(data_dir + "/" + fam + "/" + fam + "_base.fvecs", &base, &err, n)) die(err);
  if (!io::read_fvecs(data_dir + "/" + fam + "/" + fam + "_query.fvecs", &queries, &err, nq))
    die(err);
  if (base.n < n) die("base file has fewer vectors than the dataset needs");
  nq = queries.n;
  const std::string attr_path = data_dir + "/derived/" + dataset + "/attrs.ivecs";
  const bool have_attrs = fs::exists(attr_path);
  if (have_attrs) {
    if (!io::read_ivecs(attr_path, &attrs, &err, n)) die(err);
    if (attrs.n != n) die("attrs.ivecs has the wrong number of rows");
  }

  Options o;
  o.dir = dir;
  o.dim = base.dim;
  if (have_attrs) {
    for (uint32_t a = 0; a < attrs.dim; ++a) o.schema.attrs.push_back("attr" + std::to_string(a));
  }
  o.sync = sync == "every" ? SyncPolicy::EveryRecord : SyncPolicy::None;
  o.checkpoint_every = 0;  // the gate measures replay and explicit checkpoints
  fs::remove_all(dir);

  std::vector<Hits> before;
  double insert_s;
  {
    auto db = open_db(o);
    const auto t0 = Clock::now();
    for (size_t i = 0; i < n; ++i) {
      std::vector<AttrValue> av;
      if (have_attrs)
        for (uint32_t a = 0; a < attrs.dim; ++a)
          av.push_back({static_cast<AttrId>(a), static_cast<uint32_t>(attrs.row(i)[a])});
      Status s = db->Insert(i, std::span<const float>(base.row(i), base.dim), av);
      if (!s.ok()) die("Insert " + std::to_string(i) + ": " + s.ToString());
    }
    insert_s = secs(t0);
    before = run_queries(*db, queries, nq);
  }  // destroyed without a checkpoint

  uintmax_t wal_bytes = 0;
  for (const auto& e : fs::directory_iterator(dir))
    if (e.is_regular_file()) wal_bytes += e.file_size();

  const auto t1 = Clock::now();
  auto db = open_db(o);
  const double replay_s = secs(t1);
  const auto after = run_queries(*db, queries, nq);

  std::printf("insert %zu vectors: %.2f s (sync=%s)\n", n, insert_s, sync.c_str());
  std::printf("reopen + replay:    %.2f s\n", replay_s);
  std::printf("WAL size:           %.1f MiB\n", static_cast<double>(wal_bytes) / (1 << 20));
  for (size_t q = 0; q < nq; ++q) {
    if (before[q] != after[q]) {
      std::printf("Gate 1: FAIL (query %zu differs: before %zu hits, after %zu hits)\n", q,
                  before[q].size(), after[q].size());
      for (size_t j = 0; j < std::max(before[q].size(), after[q].size()); ++j) {
        const auto b = j < before[q].size() ? before[q][j] : std::pair<VecId, float>{0, -1.f};
        const auto a = j < after[q].size() ? after[q][j] : std::pair<VecId, float>{0, -1.f};
        std::printf("  rank %zu: before (%llu, %g) after (%llu, %g)\n", j,
                    static_cast<unsigned long long>(b.first), b.second,
                    static_cast<unsigned long long>(a.first), a.second);
      }
      return 1;
    }
  }
  std::printf("Gate 1: PASS (%zu queries identical)\n", nq);
  return 0;
}
