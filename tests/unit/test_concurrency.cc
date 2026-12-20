// Day 13 B: readers search while one writer inserts/removes and another thread checkpoints.
// Written to be TSan-clean by design: every shared datum is an atomic or lives inside VecDB.
#include <gtest/gtest.h>
#include <stdlib.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "core/rng.h"
#include "vecdb/db.h"

using namespace vecdb;
namespace fs = std::filesystem;

namespace {

using Hits = std::vector<std::pair<VecId, float>>;
constexpr uint32_t kDim = 8;
constexpr uint64_t kN = 600;
constexpr int kReaders = 4;

std::vector<float> RandVec(uint64_t seed) {
  std::vector<float> v(kDim);
  for (uint32_t d = 0; d < kDim; ++d)
    v[d] = static_cast<float>(splitmix64(seed * 1000003 + d) >> 40) / static_cast<float>(1 << 24);
  return v;
}

class ConcurrencyTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (fs::temp_directory_path() / "vecdb_conc_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    dir_ = tmpl;
  }
  void TearDown() override { fs::remove_all(dir_); }
  Options Opts() const {
    Options o;
    o.dir = dir_ + "/db";
    o.dim = kDim;
    o.schema.attrs = {"a"};
    o.hnsw.ef_construction = 50;
    o.sync = SyncPolicy::None;
    return o;
  }
  static std::unique_ptr<VecDB> OpenOk(const Options& o) {
    auto r = VecDB::Open(o);
    EXPECT_FALSE(is_error(r));
    if (is_error(r)) return nullptr;
    return std::get<std::unique_ptr<VecDB>>(std::move(r));
  }
  std::string dir_;
};

TEST_F(ConcurrencyTest, ReadersWhileWriterInsertsRemovesCheckpoints) {
  auto db = OpenOk(Opts());
  ASSERT_NE(db, nullptr);
  std::vector<std::atomic<uint8_t>> removed(kN);  // set after Remove(id) returned OK
  for (auto& r : removed) r.store(0);
  std::atomic<bool> stop{false};
  std::atomic<int> failures{0};
  std::atomic<uint64_t> searches{0};

  std::vector<std::thread> readers;
  for (int t = 0; t < kReaders; ++t) {
    readers.emplace_back([&, t] {
      uint64_t i = static_cast<uint64_t>(t) * 7919;
      while (!stop.load(std::memory_order_acquire)) {
        std::vector<uint8_t> gone(kN);  // removals acked before this search started
        for (uint64_t id = 0; id < kN; ++id) gone[id] = removed[id].load(std::memory_order_acquire);
        auto r = db->Search(RandVec(++i), 10, True{});
        if (is_error(r)) {
          failures.fetch_add(1);
          continue;
        }
        const Hits& h = std::get<Hits>(r);
        std::set<VecId> seen;
        bool ok = h.size() <= 10;
        for (size_t j = 0; j < h.size(); ++j) {
          ok = ok && h[j].first < kN && !gone[h[j].first] && seen.insert(h[j].first).second;
          ok = ok && (j == 0 || h[j - 1].second <= h[j].second);
        }
        if (!ok) failures.fetch_add(1);
        searches.fetch_add(1);
      }
    });
  }

  // One checkpoint per 50 acked inserts. An unpaced loop starved the writer: each checkpoint
  // holds writer_mutex across several fsyncs, std::mutex is not fair, and on a slow-fsync disk
  // (WSL2) the checkpointer re-took the lock before the writer ever woke (test hung for 30+ min).
  std::atomic<uint64_t> inserted{0};
  std::thread checkpointer([&] {
    uint64_t next = 50;
    while (!stop.load(std::memory_order_acquire)) {
      if (inserted.load(std::memory_order_acquire) < next) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        continue;
      }
      if (!db->Checkpoint().ok()) failures.fetch_add(1);
      next += 50;
    }
  });

  // The single writer thread (also the test thread): acked inserts must be visible at once.
  std::set<VecId> expect_live;
  for (uint64_t id = 0; id < kN; ++id) {
    if (!db->Insert(id, RandVec(id + 1000000), {}).ok()) {
      ADD_FAILURE() << "insert " << id;  // no ASSERT here: threads must be joined first
      break;
    }
    inserted.store(id + 1, std::memory_order_release);
    expect_live.insert(id);
    auto r = db->Search(RandVec(id + 1000000), 5, True{});
    if (is_error(r)) {
      ADD_FAILURE() << "search failed";
      break;
    }
    bool found = false;
    for (const auto& p : std::get<Hits>(r)) found = found || p.first == id;
    EXPECT_TRUE(found) << "acked insert " << id << " not visible";
    if (id % 3 == 2) {
      const VecId victim = id - 1;
      if (!db->Remove(victim).ok()) {
        ADD_FAILURE() << "remove " << victim;
        break;
      }
      removed[victim].store(1, std::memory_order_release);
      expect_live.erase(victim);
      auto r2 = db->Search(RandVec(victim + 1000000), 10, True{});
      if (is_error(r2)) {
        ADD_FAILURE() << "search failed";
        break;
      }
      for (const auto& p : std::get<Hits>(r2)) EXPECT_NE(p.first, victim) << "removed id returned";
    }
  }
  stop.store(true, std::memory_order_release);
  for (auto& th : readers) th.join();
  checkpointer.join();
  EXPECT_EQ(failures.load(), 0);
  EXPECT_GT(searches.load(), 0u);

  // No acked record lost: reopen (snapshot + WAL replay) and compare the live set.
  db.reset();
  auto db2 = OpenOk(Opts());
  ASSERT_NE(db2, nullptr);
  for (uint64_t id = 0; id < kN; ++id) {
    auto r = db2->Search(RandVec(id + 1000000), 1, True{});
    ASSERT_FALSE(is_error(r));
    const Hits& h = std::get<Hits>(r);
    if (expect_live.count(id)) {
      ASSERT_FALSE(h.empty());
      EXPECT_EQ(h[0].first, id);
    } else {
      for (const auto& p : h) EXPECT_NE(p.first, id);
    }
  }
}

TEST_F(ConcurrencyTest, SearchesDoNotShareStats) {
  auto db = OpenOk(Opts());
  ASSERT_NE(db, nullptr);
  for (uint64_t id = 0; id < 200; ++id) ASSERT_TRUE(db->Insert(id, RandVec(id), {}).ok());
  std::atomic<int> failures{0};
  std::vector<std::thread> th;
  for (int t = 0; t < kReaders; ++t) {
    th.emplace_back([&, t] {
      for (int i = 0; i < 200; ++i) {
        SearchStats st;
        auto r = db->Search(RandVec(t * 1000 + i), 5, True{}, Strategy::Auto, &st);
        if (is_error(r) || std::get<Hits>(r).size() != 5) failures.fetch_add(1);
      }
    });
  }
  for (auto& x : th) x.join();
  EXPECT_EQ(failures.load(), 0);
}

}  // namespace
