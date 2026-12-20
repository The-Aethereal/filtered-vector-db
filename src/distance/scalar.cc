#include <cmath>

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
  if (na == 0.f || nb == 0.f) return 1.0f;
  return static_cast<float>(1.0 - static_cast<double>(dot) / (std::sqrt(static_cast<double>(na)) *
                                                              std::sqrt(static_cast<double>(nb))));
}

SimdLevel detect_simd() { return SimdLevel::Scalar; }
DistFn l2_sq(SimdLevel) { return &l2_sq_scalar; }
DistFn neg_dot(SimdLevel) { return &neg_dot_scalar; }
DistFn cosine_dist(SimdLevel) { return &cosine_dist_scalar; }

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
