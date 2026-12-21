// bench_sync: VecDB insert throughput per SyncPolicy (EveryRecord / EveryN / None).
//
//   bench_sync --dir <scratch dir> [--n 5000] [--dim 128] [--policies every_record,every_n,none]
//              [--out results/<file>.json] [--note "local nvme"]
//
// --dir must be on a LOCAL disk: fsync cost is the whole point. Under WSL use a path inside the
// Linux home (~/bench_sync_tmp), NOT /mnt/c (9p: fsync is slow and unrepresentative). To compare
// with a network FS, run again with --dir on it and a different --note. Each policy gets a fresh
// sub-directory <dir>/<policy>, removed afterwards (the sub-directory must not exist beforehand).
// Reports ops/s and p50 / p99 insert latency.
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "core/rng.h"
#include "vecdb/db.h"

using namespace vecdb;

namespace {

[[noreturn]] void die(const std::string& m) {
  std::fprintf(stderr, "bench_sync: %s\n", m.c_str());
  std::exit(2);
}

struct Args {
  std::string dir, out, note;
  size_t n = 5000;
  uint32_t dim = 128;
  std::vector<std::string> policies = {"every_record", "every_n", "none"};
};

Args parse(int argc, char** argv) {
  Args a;
  for (int i = 1; i < argc; ++i) {
    const std::string k = argv[i];
    auto val = [&]() -> std::string {
      if (i + 1 >= argc) die("missing value for " + k);
      return argv[++i];
    };
    if (k == "--dir") {
      a.dir = val();
    } else if (k == "--n") {
      a.n = std::stoul(val());
    } else if (k == "--dim") {
      a.dim = static_cast<uint32_t>(std::stoul(val()));
    } else if (k == "--note") {
      a.note = val();
    } else if (k == "--out") {
      a.out = val();
    } else if (k == "--policies") {
      a.policies.clear();
      std::stringstream ss(val());
      for (std::string t; std::getline(ss, t, ',');) a.policies.push_back(t);
    } else {
      die("unknown option " + k);
    }
  }
  if (a.dir.empty()) die("--dir is required (a local-disk scratch directory)");
  if (a.n == 0 || a.dim == 0) die("--n and --dim must be >= 1");
  return a;
}

bool policy_of(const std::string& s, SyncPolicy* p) {
  if (s == "every_record")
    *p = SyncPolicy::EveryRecord;
  else if (s == "every_n")
    *p = SyncPolicy::EveryN;
  else if (s == "none")
    *p = SyncPolicy::None;
  else
    return false;
  return true;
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

struct Row {
  std::string policy;
  double ops, p50_us, p99_us, wall_s;
};

}  // namespace

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IOLBF, 0);  // line-buffered: progress shows up in logs live
  const Args a = parse(argc, argv);
  namespace fs = std::filesystem;
  std::error_code ec;
  fs::create_directories(a.dir, ec);
  if (ec) die("cannot create " + a.dir + ": " + ec.message());
  if (a.dir.rfind("/mnt/", 0) == 0)
    std::fprintf(stderr,
                 "warning: %s looks like a Windows/network mount; fsync numbers will not "
                 "represent a local disk\n",
                 a.dir.c_str());

  // Deterministic vectors, generated once so RNG cost is outside the timed loop.
  std::vector<float> data(a.n * a.dim);
  uint64_t s = 5;
  for (auto& x : data) x = static_cast<float>(static_cast<double>(splitmix64(s++) >> 11) * 0x1p-53);

  std::printf("dir=%s n=%zu dim=%u\n%-13s %12s %10s %10s\n", a.dir.c_str(), a.n, a.dim, "policy",
              "ops/s", "p50_us", "p99_us");
  std::vector<Row> rows;
  for (const auto& name : a.policies) {
    SyncPolicy pol{};
    if (!policy_of(name, &pol)) die("unknown policy " + name);
    const std::string sub = a.dir + "/" + name;
    if (fs::exists(sub)) die(sub + " already exists; remove it first");
    Options o;
    o.dir = sub;
    o.dim = a.dim;
    o.sync = pol;
    o.hnsw.ef_construction = 100;
    auto r = VecDB::Open(o);
    if (is_error(r)) die("open: " + std::get<Status>(r).ToString());
    auto db = std::get<std::unique_ptr<VecDB>>(std::move(r));
    std::vector<double> lat;
    lat.reserve(a.n);
    const auto w0 = std::chrono::steady_clock::now();
    for (size_t i = 0; i < a.n; ++i) {
      const auto q0 = std::chrono::steady_clock::now();
      Status st =
          db->Insert(static_cast<VecId>(i), std::span<const float>(&data[i * a.dim], a.dim), {});
      lat.push_back(secs_since(q0) * 1e6);
      if (!st.ok()) die("insert " + std::to_string(i) + ": " + st.ToString());
    }
    const double wall = secs_since(w0);
    std::sort(lat.begin(), lat.end());
    Row row{
        name, static_cast<double>(a.n) / wall, lat[lat.size() / 2],
        lat[std::min(lat.size() - 1, static_cast<size_t>(0.99 * static_cast<double>(lat.size())))],
        wall};
    rows.push_back(row);
    std::printf("%-13s %12.0f %10.1f %10.1f\n", name.c_str(), row.ops, row.p50_us, row.p99_us);
    db.reset();
    fs::remove_all(sub, ec);
  }

  const std::string commit = shell1("git rev-parse --short HEAD 2>/dev/null");
  char host[256] = {0};
  gethostname(host, sizeof host - 1);
  char date[32];
  const std::time_t now = std::time(nullptr);
  std::strftime(date, sizeof date, "%Y-%m-%d", std::localtime(&now));
  if (a.out.empty()) return 0;
  std::ofstream f(a.out);
  if (!f) die("cannot write " + a.out + " (does the directory exist?)");
  f << "{\n  \"run\": {\"tool\": \"bench_sync\", \"date\": \"" << date << "\", \"commit\": \""
    << commit << "\", \"host\": \"" << host << "\", \"build\": \"" << VECDB_BUILD_INFO
    << "\", \"dir\": \"" << a.dir << "\", \"note\": \"" << a.note << "\"},\n";
  f << "  \"params\": {\"n\": " << a.n << ", \"dim\": " << a.dim << "},\n  \"points\": [\n";
  char buf[320];
  for (size_t i = 0; i < rows.size(); ++i) {
    std::snprintf(buf, sizeof buf,
                  "    {\"policy\": \"%s\", \"ops_per_s\": %.1f, \"p50_us\": %.1f, \"p99_us\": "
                  "%.1f, \"wall_s\": %.4f}%s\n",
                  rows[i].policy.c_str(), rows[i].ops, rows[i].p50_us, rows[i].p99_us,
                  rows[i].wall_s, i + 1 < rows.size() ? "," : "");
    f << buf;
  }
  f << "  ]\n}\n";
  std::printf("wrote %s\n", a.out.c_str());
  return 0;
}
