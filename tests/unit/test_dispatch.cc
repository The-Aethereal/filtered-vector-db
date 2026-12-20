// Runtime SIMD dispatch: VECDB_SIMD override, and scalar vs AVX2 kernels give the same HNSW
// results.
#include <gtest/gtest.h>
#include <stdlib.h>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/rng.h"
#include "distance/distance.h"
#include "index/hnsw.h"

using namespace vecdb;

namespace {

bool have_avx2() {
#if defined(__x86_64__)
  return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
#else
  return false;
#endif
}

// Restores VECDB_SIMD when the test ends.
struct EnvGuard {
  std::string saved;
  bool had;
  EnvGuard() {
    const char* e = getenv("VECDB_SIMD");
    had = e != nullptr;
    if (had) saved = e;
  }
  ~EnvGuard() {
    if (had) {
      setenv("VECDB_SIMD", saved.c_str(), 1);
    } else {
      unsetenv("VECDB_SIMD");
    }
  }
};

std::vector<float> points(size_t n, uint32_t dim, uint64_t seed) {
  uint64_t s = seed;
  std::vector<float> v(n * dim);
  for (auto& x : v) x = static_cast<float>(static_cast<double>(splitmix64(s++) >> 40) / 16777216.0);
  return v;
}

}  // namespace

TEST(Dispatch, EnvOverride) {
  EnvGuard g;
  setenv("VECDB_SIMD", "scalar", 1);
  EXPECT_EQ(detect_simd(), SimdLevel::Scalar);
  EXPECT_STREQ(simd_name(detect_simd()), "scalar");
  unsetenv("VECDB_SIMD");
  EXPECT_EQ(detect_simd(), have_avx2() ? SimdLevel::AVX2 : SimdLevel::Scalar);
  setenv("VECDB_SIMD", "avx2", 1);  // never worse than detection
  EXPECT_EQ(detect_simd(), have_avx2() ? SimdLevel::AVX2 : SimdLevel::Scalar);
  EXPECT_STREQ(simd_name(SimdLevel::AVX2), "avx2");
}

TEST(Dispatch, ScalarVsAvx2SameResults) {
  if (!have_avx2()) GTEST_SKIP() << "CPU lacks AVX2/FMA";
  constexpr uint32_t dim = 64;
  constexpr size_t n = 3000, nq = 100, k = 10;
  auto v = points(n + nq, dim, 5);
  HnswParams p;
  p.M = 16;
  p.ef_construction = 100;
  HnswIndex a(dim, p, l2_sq(SimdLevel::Scalar), n), b(dim, p, l2_sq(SimdLevel::AVX2), n);
  for (size_t i = 0; i < n; ++i) {
    a.insert(v.data() + i * dim);
    b.insert(v.data() + i * dim);
  }
  auto all = [](NodeId) { return true; };
  double overlap = 0;
  for (size_t q = 0; q < nq; ++q) {
    const float* qv = v.data() + (n + q) * dim;
    auto ra = a.search(qv, k, 100, all, FilterMode::Strict);
    auto rb = b.search(qv, k, 100, all, FilterMode::Strict);
    ASSERT_EQ(ra.size(), rb.size());
    for (const auto& x : ra) {
      for (const auto& y : rb) {
        if (x.id == y.id) {
          overlap += 1;
          EXPECT_NEAR(x.dist, y.dist, 1e-5 * std::max(1.0f, std::fabs(x.dist)));
        }
      }
    }
  }
  EXPECT_GE(overlap / (nq * k), 0.999);
}
