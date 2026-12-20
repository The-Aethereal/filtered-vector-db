// Day 10 (B): power-loss loop. Random workloads on FaultInjectionEnv, SimulatePowerLoss at a random
// point, reopen, check the durability invariant (see tools/powerloss_lib.h).
// VECDB_POWERLOSS_ITERS raises the iteration count (default 200 per sync policy).
#include <gtest/gtest.h>
#include <stdlib.h>

#include <filesystem>
#include <string>

#include "../../tools/powerloss_lib.h"

using namespace vecdb;
namespace fs = std::filesystem;

namespace {

constexpr uint64_t kCiIters = 200;

uint64_t Iters() {
  if (const char* e = std::getenv("VECDB_POWERLOSS_ITERS")) {
    const uint64_t n = std::strtoull(e, nullptr, 10);
    if (n > 0) return n;
  }
  return kCiIters;
}

class PowerLossTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (fs::temp_directory_path() / "vecdb_pl_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    root_ = tmpl;
  }
  void TearDown() override { fs::remove_all(root_); }
  void Loop(SyncPolicy sync, uint64_t base) {
    const uint64_t n = Iters();
    for (uint64_t i = 0; i < n; ++i) {
      const std::string err = powerloss::RunIteration(base + i, sync, root_ + "/db");
      ASSERT_TRUE(err.empty()) << err;
    }
  }
  std::string root_;
};

TEST_F(PowerLossTest, EveryRecordKeepsEveryAckedRecord) { Loop(SyncPolicy::EveryRecord, 1000); }

TEST_F(PowerLossTest, EveryNKeepsEverythingUpToLastCheckpoint) { Loop(SyncPolicy::EveryN, 500000); }

}  // namespace
