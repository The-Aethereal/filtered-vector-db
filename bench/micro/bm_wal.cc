#include <benchmark/benchmark.h>

#include <cstdint>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

#include "storage/crc32c.h"
#include "storage/posix_env.h"
#include "storage/wal.h"

using namespace vecdb;

namespace {

constexpr uint32_t kDim = 128;
constexpr uint32_t kRecords = 20000;

std::string tmp_dir() {
  char tpl[] = "/tmp/vecdb_bm_wal_XXXXXX";
  const char* d = mkdtemp(tpl);
  return d ? d : "/tmp";
}

WalRecord make_record(uint64_t lsn, std::mt19937& g) {
  std::normal_distribution<float> nd(0.f, 1.f);
  WalRecord r;
  r.type = RecType::Insert;
  r.lsn = lsn;
  r.id = static_cast<VecId>(lsn);
  r.vec.resize(kDim);
  for (float& x : r.vec) x = nd(g);
  r.attrs = {{0, static_cast<uint32_t>(g() % 1000)}, {1, static_cast<uint32_t>(g() % 100)}};
  return r;
}

// Writes a WAL of kRecords inserts; returns its size in bytes.
uint64_t write_wal(Env* env, const std::string& path) {
  std::mt19937 g(7);
  auto w = WalWriter::Create(env, path, kDim, 1, SyncPolicy::None);
  if (std::holds_alternative<Status>(w)) return 0;
  auto& wr = std::get<std::unique_ptr<WalWriter>>(w);
  for (uint32_t i = 0; i < kRecords; ++i) {
    if (!wr->Append(make_record(i + 1, g)).ok()) return 0;
  }
  if (!wr->Sync().ok()) return 0;
  return env->FileSize(path);
}

}  // namespace

static void BM_WalAppend(benchmark::State& s) {
  auto env = NewPosixEnv();
  const std::string dir = tmp_dir();
  const std::string path = dir + "/wal.log";
  std::mt19937 g(7);
  std::vector<WalRecord> recs;
  for (uint32_t i = 0; i < kRecords; ++i) recs.push_back(make_record(i + 1, g));
  uint64_t bytes = 0;
  for (auto _ : s) {
    s.PauseTiming();
    env->Remove(path);
    auto w = WalWriter::Create(env.get(), path, kDim, 1, SyncPolicy::None);
    if (std::holds_alternative<Status>(w)) {
      s.SkipWithError("WalWriter::Create failed");
      break;
    }
    auto& wr = std::get<std::unique_ptr<WalWriter>>(w);
    s.ResumeTiming();
    for (const WalRecord& r : recs) {
      if (!wr->Append(r).ok()) {
        s.SkipWithError("Append failed");
        return;
      }
    }
    s.PauseTiming();
    wr.reset();
    bytes += env->FileSize(path);
    s.ResumeTiming();
  }
  s.SetItemsProcessed(static_cast<int64_t>(s.iterations()) * kRecords);
  s.SetBytesProcessed(static_cast<int64_t>(bytes));
  env->Remove(path);
}
BENCHMARK(BM_WalAppend)->Unit(benchmark::kMillisecond);

static void BM_WalReadAll(benchmark::State& s) {
  auto env = NewPosixEnv();
  const std::string path = tmp_dir() + "/wal.log";
  const uint64_t size = write_wal(env.get(), path);
  if (size == 0) {
    s.SkipWithError("could not write the WAL");
    return;
  }
  for (auto _ : s) {
    auto r = WalReader::Open(env.get(), path, kDim);
    if (std::holds_alternative<Status>(r)) {
      s.SkipWithError("WalReader::Open failed");
      break;
    }
    auto& rd = std::get<std::unique_ptr<WalReader>>(r);
    uint64_t n = 0;
    while (auto rec = rd->Next()) ++n;
    benchmark::DoNotOptimize(n);
  }
  s.SetItemsProcessed(static_cast<int64_t>(s.iterations()) * kRecords);
  s.SetBytesProcessed(static_cast<int64_t>(s.iterations()) * static_cast<int64_t>(size));
  env->Remove(path);
}
BENCHMARK(BM_WalReadAll)->Unit(benchmark::kMillisecond);

static void BM_Crc32c(benchmark::State& s) {
  std::vector<std::byte> buf(static_cast<size_t>(s.range(0)));
  std::mt19937 g(3);
  for (auto& b : buf) b = static_cast<std::byte>(g());
  for (auto _ : s) benchmark::DoNotOptimize(crc32c(buf));
  s.SetBytesProcessed(static_cast<int64_t>(s.iterations()) * s.range(0));
}
BENCHMARK(BM_Crc32c)->Arg(64)->Arg(1 << 10)->Arg(1 << 16)->Arg(1 << 20);

BENCHMARK_MAIN();
