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

SimdLevel detect_simd() { return SimdLevel::Scalar; }
DistFn l2_sq(SimdLevel) { return &l2_sq_scalar; }
DistFn neg_dot(SimdLevel) { return &neg_dot_scalar; }

}  // namespace vecdb
