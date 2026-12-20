// Accuracy of the scalar, AVX2 and NEON distance kernels against a double-precision reference.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

#include "distance/distance.h"

namespace {

using vecdb::DistFn;
using vecdb::SimdLevel;

const size_t kDims[] = {1, 7, 8, 15, 16, 31, 32, 33, 127, 128, 129, 960};

bool have_avx2() {
#if defined(__x86_64__)
  return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
#else
  return false;
#endif
}

bool have_neon() {
#if defined(__aarch64__)
  return true;
#else
  return false;
#endif
}

// Relative error with a floor on the denominator. 1e-6 everywhere except cosine distance, where
// 1 - cos cancels to ~0 for (anti)parallel vectors (e.g. dim 1) and float rounding of ~1e-7 is
// unavoidable, so the floor there is 1 (distances live in [0, 2]).
double rel_err(double x, double ref, double floor) {
  return std::fabs(x - ref) / std::max(std::fabs(ref), floor);
}

double ref_l2(const std::vector<float>& a, const std::vector<float>& b) {
  double s = 0;
  for (size_t i = 0; i < a.size(); ++i) {
    const double d = double(a[i]) - double(b[i]);
    s += d * d;
  }
  return s;
}
double ref_dot(const std::vector<float>& a, const std::vector<float>& b) {
  double s = 0;
  for (size_t i = 0; i < a.size(); ++i) s += double(a[i]) * double(b[i]);
  return s;
}
double ref_cos(const std::vector<float>& a, const std::vector<float>& b) {
  return 1.0 - ref_dot(a, b) / (std::sqrt(ref_dot(a, a)) * std::sqrt(ref_dot(b, b)));
}

// Runs `fn` over random pairs for every dim; returns the max relative error vs `ref`.
template <class Ref>
double max_err(DistFn fn, Ref ref, double sign, bool offset, double floor = 1e-6) {
  std::mt19937 rng(12345);
  double worst = 0;
  for (size_t dim : kDims) {
    for (int rep = 0; rep < 50; ++rep) {
      // Differing magnitudes per vector; negative values included. `offset` shifts both vectors
      // so dot/cosine stay away from zero (relative error is ill-defined near cancellation).
      const float sa = std::uniform_real_distribution<float>(0.1f, 100.f)(rng);
      const float sb = std::uniform_real_distribution<float>(0.1f, 100.f)(rng);
      std::normal_distribution<float> n(0.f, 1.f);
      std::vector<float> a(dim), b(dim);
      for (size_t i = 0; i < dim; ++i) {
        a[i] = n(rng) * sa + (offset ? sa : 0.f);
        b[i] = n(rng) * sb + (offset ? sb : 0.f);
      }
      worst =
          std::max(worst, rel_err(sign * double(fn(a.data(), b.data(), dim)), ref(a, b), floor));
    }
  }
  return worst;
}

constexpr double kTol = 1e-5;

void check_level(SimdLevel level, const char* name) {
  const double l2 = max_err(vecdb::l2_sq(level), ref_l2, 1.0, false);
  const double dot = max_err(vecdb::neg_dot(level), ref_dot, -1.0, true);
  const double cosd = max_err(vecdb::cosine_dist(level), ref_cos, 1.0, false, 1.0);
  std::printf("[ max rel err ] %-6s l2=%.3g dot=%.3g cosine=%.3g\n", name, l2, dot, cosd);
  EXPECT_LT(l2, kTol);
  EXPECT_LT(dot, kTol);
  EXPECT_LT(cosd, kTol);
}

}  // namespace

TEST(Distance, ScalarAccuracy) { check_level(SimdLevel::Scalar, "scalar"); }

TEST(Distance, Avx2Accuracy) {
  if (!have_avx2()) GTEST_SKIP() << "CPU lacks AVX2/FMA";
  check_level(SimdLevel::AVX2, "avx2");
}

TEST(Distance, Avx2HandlesAllTailsAndSignedDot) {
  if (!have_avx2()) GTEST_SKIP() << "CPU lacks AVX2/FMA";
  // Exact small-integer inputs: every dim 1..70 must match exactly (sums are exactly
  // representable).
  for (size_t dim = 1; dim <= 70; ++dim) {
    std::vector<float> a(dim), b(dim);
    for (size_t i = 0; i < dim; ++i) {
      a[i] = float(int(i % 7) - 3);
      b[i] = float(int(i % 5) - 2);
    }
    EXPECT_EQ(vecdb::l2_sq(SimdLevel::AVX2)(a.data(), b.data(), dim), ref_l2(a, b)) << dim;
    EXPECT_EQ(vecdb::neg_dot(SimdLevel::AVX2)(a.data(), b.data(), dim), -ref_dot(a, b)) << dim;
  }
}

TEST(Distance, NeonAccuracy) {
  if (!have_neon()) GTEST_SKIP() << "not aarch64";
  check_level(SimdLevel::NEON, "neon");
}

TEST(Distance, NeonHandlesAllTailsAndSignedDot) {
  if (!have_neon()) GTEST_SKIP() << "not aarch64";
  for (size_t dim = 1; dim <= 70; ++dim) {
    std::vector<float> a(dim), b(dim);
    for (size_t i = 0; i < dim; ++i) {
      a[i] = float(int(i % 7) - 3);
      b[i] = float(int(i % 5) - 2);
    }
    EXPECT_EQ(vecdb::l2_sq(SimdLevel::NEON)(a.data(), b.data(), dim), ref_l2(a, b)) << dim;
    EXPECT_EQ(vecdb::neg_dot(SimdLevel::NEON)(a.data(), b.data(), dim), -ref_dot(a, b)) << dim;
  }
}

TEST(Distance, CosineZeroVectorIsOne) {
  for (SimdLevel level : {SimdLevel::Scalar, SimdLevel::AVX2, SimdLevel::NEON}) {
    if (level == SimdLevel::AVX2 && !have_avx2()) continue;
    if (level == SimdLevel::NEON && !have_neon()) continue;
    for (size_t dim : kDims) {
      std::vector<float> z(dim, 0.f), v(dim, 1.5f);
      DistFn f = vecdb::cosine_dist(level);
      EXPECT_EQ(f(z.data(), v.data(), dim), 1.f) << dim;
      EXPECT_EQ(f(v.data(), z.data(), dim), 1.f) << dim;
      EXPECT_EQ(f(z.data(), z.data(), dim), 1.f) << dim;
      EXPECT_NEAR(f(v.data(), v.data(), dim), 0.f, 1e-6) << dim;
    }
  }
}
