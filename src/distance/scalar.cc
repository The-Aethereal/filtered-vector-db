#include <cmath>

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

// NEON is part of the aarch64 baseline, so it is always available there. x86 stays Scalar until
// the Day 11 AVX2 dispatch; AVX2 kernels are returned on request only (the caller must know the
// CPU supports them).
SimdLevel detect_simd() {
#if defined(__aarch64__)
  return SimdLevel::NEON;
#else
  return SimdLevel::Scalar;
#endif
}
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

}  // namespace vecdb
