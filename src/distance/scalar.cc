#include <cmath>

#include "distance/avx2.h"
#include "distance/distance.h"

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

SimdLevel detect_simd() { return SimdLevel::Scalar; }
// AVX2 kernels are returned on request only; the caller must know the CPU supports them (Day 11).
DistFn l2_sq(SimdLevel l) { return l == SimdLevel::AVX2 ? &l2_sq_avx2 : &l2_sq_scalar; }
DistFn neg_dot(SimdLevel l) { return l == SimdLevel::AVX2 ? &neg_dot_avx2 : &neg_dot_scalar; }
DistFn cosine_dist(SimdLevel l) {
  return l == SimdLevel::AVX2 ? &cosine_dist_avx2 : &cosine_dist_scalar;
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
