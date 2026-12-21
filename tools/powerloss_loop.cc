// powerloss_loop: N simulated power losses on VecDB over FaultInjectionEnv, 0 violations expected.
//
//   powerloss_loop [--iters 1000] [--seed 1] [--dir /tmp/powerloss_loop]
// Each iteration runs under both SyncPolicy::EveryRecord and SyncPolicy::EveryN.
// Exit code 0 = PASS, 1 = at least one violation, 2 = usage error.
#include <stdio.h>
#include <stdlib.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include "powerloss_lib.h"

using namespace vecdb;

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IOLBF, 0);  // line-buffered: progress shows up in logs live
  uint64_t iters = 1000, seed = 1;
  std::string dir = (std::filesystem::temp_directory_path() / "powerloss_loop").string();
  for (int i = 1; i < argc; ++i) {
    const bool has = i + 1 < argc;
    if (!std::strcmp(argv[i], "--iters") && has) {
      iters = std::strtoull(argv[++i], nullptr, 10);
    } else if (!std::strcmp(argv[i], "--seed") && has) {
      seed = std::strtoull(argv[++i], nullptr, 10);
    } else if (!std::strcmp(argv[i], "--dir") && has) {
      dir = argv[++i];
    } else {
      std::fprintf(stderr, "usage: powerloss_loop [--iters N] [--seed S] [--dir D]\n");
      return 2;
    }
  }
  const auto t0 = std::chrono::steady_clock::now();
  uint64_t violations = 0;
  for (uint64_t i = 0; i < iters; ++i) {
    for (SyncPolicy sync : {SyncPolicy::EveryRecord, SyncPolicy::EveryN}) {
      const std::string err = powerloss::RunIteration(seed * 1000003 + i, sync, dir + "/db");
      if (!err.empty()) {
        ++violations;
        std::printf("VIOLATION %s\n", err.c_str());
      }
    }
    if ((i + 1) % 100 == 0)
      std::printf("%llu / %llu iterations, %llu violations\n",
                  static_cast<unsigned long long>(i + 1), static_cast<unsigned long long>(iters),
                  static_cast<unsigned long long>(violations));
  }
  std::filesystem::remove_all(dir);
  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  std::printf("powerloss_loop: %llu iterations x 2 policies, %llu violations, %.1fs: %s\n",
              static_cast<unsigned long long>(iters), static_cast<unsigned long long>(violations),
              secs, violations == 0 ? "PASS" : "FAIL");
  return violations == 0 ? 0 : 1;
}
