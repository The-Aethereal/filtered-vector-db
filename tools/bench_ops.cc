// bench_ops: cost of the operations around a search, on generated data. One line per measurement.
//
//   bench_ops [--n 40000] [--dim 64] [--dir PATH] [--only delete,range,stall,reopen,durable]
//
//   delete   time per Remove() with 10 and with n distinct attribute values
//   range    time per filtered search, range over 10 % of the rows, 10 and n distinct values
//   stall    slowest search while Checkpoint() and Compact() run in another thread
//   reopen   Open() by WAL replay and by snapshot
//   durable  acknowledged inserts per second with an fsync each, and in batches if the API has them
//
// It uses only the 1.0.1 API unless VECDB_HAS_BATCH is defined by vecdb/db.h, so the same file
// measures an old and a new engine: build it inside a checkout of either one.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "core/rng.h"
#include "vecdb/db.h"

using namespace vecdb;
using Clock = std::chrono::steady_clock;

namespace {

double Ms(Clock::time_point t0) {
  return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

[[noreturn]] void Die(const std::string& m) {
  std::fprintf(stderr, "bench_ops: %s\n", m.c_str());
  std::exit(1);
}
void Check(const Status& s) {
  if (!s.ok()) Die(s.ToString());
}

std::vector<float> Vec(uint64_t seed, uint32_t dim) {
  std::vector<float> v(dim);
  for (uint32_t d = 0; d < dim; ++d)
    v[d] = static_cast<float>(splitmix64(seed * 1000003 + d) >> 40) / static_cast<float>(1 << 24);
  return v;
}

std::unique_ptr<VecDB> OpenDb(const std::string& dir, uint32_t dim, uint32_t efc, SyncPolicy sync) {
  Options o;
  o.dir = dir;
  o.dim = dim;
  o.schema.attrs = {"few", "many"};
  o.hnsw.ef_construction = efc;
  o.sync = sync;
#ifdef VECDB_HAS_BATCH
  o.checkpoint_every = 0;  // every checkpoint here is measured
#endif
  auto r = VecDB::Open(o);
  if (is_error(r)) Die(std::get<Status>(r).ToString());
  return std::get<std::unique_ptr<VecDB>>(std::move(r));
}

// Row i: few = i % 10, many = `distinct` values, both spread evenly over the rows.
void Fill(VecDB& db, uint32_t n, uint32_t dim, uint32_t distinct) {
  for (uint32_t i = 0; i < n; ++i) {
    const AttrValue at[] = {{0, i % 10}, {1, i % distinct}};
    Check(db.Insert(i, Vec(i, dim), at));
  }
}

void BenchDeleteAndRange(const std::string& dir, uint32_t n, bool del, bool range) {
  constexpr uint32_t kDim = 16, kDeletes = 1000, kQueries = 1000;
  for (const uint32_t distinct : {10u, n}) {
    std::filesystem::remove_all(dir);
    auto db = OpenDb(dir, kDim, 40, SyncPolicy::None);
    Fill(*db, n, kDim, distinct);
    if (range) {
      const FilterExpr f = Range{1, 0, distinct / 10 - 1};  // 10 % of the rows
      std::vector<double> ms;
      size_t hits = 0;
      for (uint32_t q = 0; q < kQueries; ++q) {
        const auto v = Vec(9000000 + q, kDim);
        const auto t0 = Clock::now();
        auto r = db->Search(v, 10, f);
        ms.push_back(Ms(t0));
        if (is_error(r)) Die("search failed");
        hits += std::get<0>(r).size();
      }
      if (hits != size_t{kQueries} * 10) Die("range search returned too few rows");
      std::nth_element(ms.begin(), ms.begin() + kQueries / 2, ms.end());
      std::printf("range   distinct=%-6u median %.4f ms per search\n", distinct, ms[kQueries / 2]);
    }
    if (del) {
      const auto t0 = Clock::now();
      for (uint32_t i = 0; i < kDeletes; ++i) Check(db->Remove(i * (n / kDeletes)));
      std::printf("delete  distinct=%-6u %.4f ms per delete\n", distinct, Ms(t0) / kDeletes);
    }
  }
}

// Runs `op` while two threads search; prints how long it took and the slowest search during it.
template <class Op>
void Stall(const char* name, VecDB& db, uint32_t dim, const Op& op) {
  std::atomic<bool> stop{false};
  std::atomic<uint64_t> count{0};
  std::vector<double> worst(2, 0.0);
  std::vector<std::thread> readers;
  for (size_t t = 0; t < worst.size(); ++t)
    readers.emplace_back([&, t] {
      for (uint64_t i = t * 1000000; !stop.load(); ++i) {
        const auto v = Vec(7000000 + i, dim);
        const auto t0 = Clock::now();
        auto r = db.Search(v, 10, True{});
        worst[t] = std::max(worst[t], Ms(t0));
        if (is_error(r)) Die("search failed");
        count.fetch_add(1);
      }
    });
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  const uint64_t before = count.load();
  const auto t0 = Clock::now();
  op();
  const double took = Ms(t0);
  const uint64_t during = count.load() - before;
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  stop.store(true);
  for (auto& t : readers) t.join();
  std::printf("stall   %-10s took %8.1f ms, %7llu searches meanwhile, slowest search %8.2f ms\n",
              name, took, static_cast<unsigned long long>(during),
              *std::max_element(worst.begin(), worst.end()));
}

void BenchStallAndReopen(const std::string& dir, uint32_t n, uint32_t dim, bool stall,
                         bool reopen) {
  std::filesystem::remove_all(dir);
  auto db = OpenDb(dir, dim, 200, SyncPolicy::None);
  auto t0 = Clock::now();
  Fill(*db, n, dim, 1000);
  std::printf("build   %u x %u-d: %.2f s\n", n, dim, Ms(t0) / 1000);
  if (reopen) {
    db.reset();
    t0 = Clock::now();
    db = OpenDb(dir, dim, 200, SyncPolicy::None);
    std::printf("reopen  by WAL replay: %.3f s\n", Ms(t0) / 1000);
  }
  const auto checkpoint = [&] { Check(db->Checkpoint()); };
  if (stall) {
    Stall("checkpoint", *db, dim, checkpoint);
  } else {
    checkpoint();
  }
  if (reopen) {
    db.reset();
    t0 = Clock::now();
    db = OpenDb(dir, dim, 200, SyncPolicy::None);
    std::printf("reopen  by snapshot: %.3f s\n", Ms(t0) / 1000);
  }
  if (stall) {
    for (uint32_t i = 0; i < n; i += 5) Check(db->Remove(i));
    Stall("compact", *db, dim, [&] { Check(db->Compact()); });
  }
}

void BenchDurable(const std::string& dir) {
  constexpr uint32_t kDim = 128, kN = 1000;
  std::filesystem::remove_all(dir);
  auto db = OpenDb(dir, kDim, 200, SyncPolicy::EveryRecord);
  std::vector<std::vector<float>> vecs;
  for (uint32_t i = 0; i < 5 * kN; ++i) vecs.push_back(Vec(i, kDim));
  auto t0 = Clock::now();
  for (uint32_t i = 0; i < kN; ++i) Check(db->Insert(i, vecs[i], {}));
  std::printf("durable one insert per fsync: %.0f inserts/s\n", kN / Ms(t0) * 1000);
#ifdef VECDB_HAS_BATCH
  uint32_t next = kN;
  for (const uint32_t size : {32u, 256u}) {
    const uint32_t first = next;
    t0 = Clock::now();
    while (next < first + 2 * kN - 2 * kN % size) {
      std::vector<InsertItem> items;
      for (uint32_t j = 0; j < size; ++j, ++next) items.push_back({next, vecs[next], {}});
      Check(db->InsertBatch(items));
    }
    std::printf("durable batches of %u: %.0f inserts/s\n", size, (next - first) / Ms(t0) * 1000);
  }
#endif
}

}  // namespace

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IOLBF, 0);
  uint32_t n = 40000, dim = 64;
  std::string only = "delete,range,stall,reopen,durable";
  std::string dir = (std::filesystem::temp_directory_path() / "vecdb_bench_ops").string();
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::string k = argv[i], v = argv[i + 1];
    if (k == "--n") {
      n = static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 10));
    } else if (k == "--dim") {
      dim = static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 10));
    } else if (k == "--dir") {
      dir = v;
    } else if (k == "--only") {
      only = v;
    } else {
      Die("unknown flag " + k);
    }
  }
  if (argc % 2 == 0) Die("every flag needs a value");
  if (n < 10000 || dim == 0) Die("--n must be >= 10000 and --dim > 0");
  const auto want = [&](const char* s) { return only.find(s) != std::string::npos; };
  if (want("delete") || want("range")) BenchDeleteAndRange(dir, n, want("delete"), want("range"));
  if (want("stall") || want("reopen"))
    BenchStallAndReopen(dir, n, dim, want("stall"), want("reopen"));
  if (want("durable")) BenchDurable(dir);
  std::filesystem::remove_all(dir);
  return 0;
}
