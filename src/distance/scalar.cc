#include <cmath>
#include <cstdlib>
#include <cstring>

#include "distance/avx2.h"
#include "distance/distance.h"
#include "distance/neon.h"

namespace vecdb {

float l2_sq_scalar(const float* a, const float* b, size_t dim) {
  float s = 0.f;
  for (size_t i = 0; i < dim; ++i) {
    const float d = a[i] - b[i];
    s += d * d;
  }
  return s;
}

float neg_dot_scalar(const float* a, const float* b, size_t dim) {
  float s = 0.f;
  for (size_t i = 0; i < dim; ++i) s += a[i] * b[i];
  return -s;
}

float cosine_dist_scalar(const float* a, const float* b, size_t dim) {
  float dot = 0.f, na = 0.f, nb = 0.f;
  for (size_t i = 0; i < dim; ++i) {
    dot += a[i] * b[i];
    na += a[i] * a[i];
    nb += b[i] * b[i];
  }
  if (na == 0.f || nb == 0.f) return 1.f;
  return static_cast<float>(
      1.0 - dot / (std::sqrt(static_cast<double>(na)) * std::sqrt(static_cast<double>(nb))));
}

SimdLevel detect_simd() {
  // VECDB_SIMD=scalar|avx2 overrides detection (benchmarking). "avx2" on a CPU without it is
  // ignored: running AVX2 code there would crash.
  const char* env = std::getenv("VECDB_SIMD");
  if (env != nullptr && std::strcmp(env, "scalar") == 0) return SimdLevel::Scalar;
#if defined(__x86_64__)
  if (__builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma")) return SimdLevel::AVX2;
#elif defined(__aarch64__)
  return SimdLevel::NEON;  // part of the aarch64 baseline
#endif
  return SimdLevel::Scalar;
}

const char* simd_name(SimdLevel l) {
  switch (l) {
    case SimdLevel::AVX2:
      return "avx2";
    case SimdLevel::NEON:
      return "neon";
    case SimdLevel::Scalar:
      break;
  }
  return "scalar";
}

// AVX2 kernels are returned on request only; detect_simd() is the safe way to pick the level.
DistFn l2_sq(SimdLevel l) {
  if (l == SimdLevel::AVX2) return &l2_sq_avx2;
  if (l == SimdLevel::NEON) return &l2_sq_neon;
  return &l2_sq_scalar;
}
DistFn neg_dot(SimdLevel l) {
  if (l == SimdLevel::AVX2) return &neg_dot_avx2;
  if (l == SimdLevel::NEON) return &neg_dot_neon;
  return &neg_dot_scalar;
}
DistFn cosine_dist(SimdLevel l) {
  if (l == SimdLevel::AVX2) return &cosine_dist_avx2;
  if (l == SimdLevel::NEON) return &cosine_dist_neon;
  return &cosine_dist_scalar;
}

DistFn dist_for(Metric m, SimdLevel lvl) {
  switch (m) {
    case Metric::L2:
      return l2_sq(lvl);
    case Metric::InnerProduct:
      return neg_dot(lvl);
    case Metric::Cosine:
      return cosine_dist(lvl);
  }
  return nullptr;
}

}  // namespace vecdb
