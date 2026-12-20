#include "distance/neon.h"

#include "distance/distance.h"

#if defined(__aarch64__)

#include <arm_neon.h>

#include <cmath>

// NEON is part of the aarch64 baseline, so no target attribute or CPU check is needed.
namespace vecdb {

float l2_sq_neon(const float* a, const float* b, size_t dim) {
  float32x4_t s0 = vdupq_n_f32(0.f), s1 = s0, s2 = s0, s3 = s0;
  size_t i = 0;
  for (; i + 16 <= dim; i += 16) {
    const float32x4_t d0 = vsubq_f32(vld1q_f32(a + i), vld1q_f32(b + i));
    const float32x4_t d1 = vsubq_f32(vld1q_f32(a + i + 4), vld1q_f32(b + i + 4));
    const float32x4_t d2 = vsubq_f32(vld1q_f32(a + i + 8), vld1q_f32(b + i + 8));
    const float32x4_t d3 = vsubq_f32(vld1q_f32(a + i + 12), vld1q_f32(b + i + 12));
    s0 = vfmaq_f32(s0, d0, d0);
    s1 = vfmaq_f32(s1, d1, d1);
    s2 = vfmaq_f32(s2, d2, d2);
    s3 = vfmaq_f32(s3, d3, d3);
  }
  for (; i + 4 <= dim; i += 4) {
    const float32x4_t d = vsubq_f32(vld1q_f32(a + i), vld1q_f32(b + i));
    s0 = vfmaq_f32(s0, d, d);
  }
  float s = vaddvq_f32(vaddq_f32(vaddq_f32(s0, s1), vaddq_f32(s2, s3)));
  for (; i < dim; ++i) {
    const float d = a[i] - b[i];
    s += d * d;
  }
  return s;
}

float neg_dot_neon(const float* a, const float* b, size_t dim) {
  float32x4_t s0 = vdupq_n_f32(0.f), s1 = s0, s2 = s0, s3 = s0;
  size_t i = 0;
  for (; i + 16 <= dim; i += 16) {
    s0 = vfmaq_f32(s0, vld1q_f32(a + i), vld1q_f32(b + i));
    s1 = vfmaq_f32(s1, vld1q_f32(a + i + 4), vld1q_f32(b + i + 4));
    s2 = vfmaq_f32(s2, vld1q_f32(a + i + 8), vld1q_f32(b + i + 8));
    s3 = vfmaq_f32(s3, vld1q_f32(a + i + 12), vld1q_f32(b + i + 12));
  }
  for (; i + 4 <= dim; i += 4) s0 = vfmaq_f32(s0, vld1q_f32(a + i), vld1q_f32(b + i));
  float s = vaddvq_f32(vaddq_f32(vaddq_f32(s0, s1), vaddq_f32(s2, s3)));
  for (; i < dim; ++i) s += a[i] * b[i];
  return -s;
}

// Single pass: dot, |a|^2 and |b|^2 together, 4 floats per step.
float cosine_dist_neon(const float* a, const float* b, size_t dim) {
  float32x4_t d0 = vdupq_n_f32(0.f), d1 = d0, na0 = d0, na1 = d0, nb0 = d0, nb1 = d0;
  size_t i = 0;
  for (; i + 8 <= dim; i += 8) {
    const float32x4_t a0 = vld1q_f32(a + i), b0 = vld1q_f32(b + i);
    const float32x4_t a1 = vld1q_f32(a + i + 4), b1 = vld1q_f32(b + i + 4);
    d0 = vfmaq_f32(d0, a0, b0);
    d1 = vfmaq_f32(d1, a1, b1);
    na0 = vfmaq_f32(na0, a0, a0);
    na1 = vfmaq_f32(na1, a1, a1);
    nb0 = vfmaq_f32(nb0, b0, b0);
    nb1 = vfmaq_f32(nb1, b1, b1);
  }
  for (; i + 4 <= dim; i += 4) {
    const float32x4_t av = vld1q_f32(a + i), bv = vld1q_f32(b + i);
    d0 = vfmaq_f32(d0, av, bv);
    na0 = vfmaq_f32(na0, av, av);
    nb0 = vfmaq_f32(nb0, bv, bv);
  }
  float dot = vaddvq_f32(vaddq_f32(d0, d1));
  float na = vaddvq_f32(vaddq_f32(na0, na1));
  float nb = vaddvq_f32(vaddq_f32(nb0, nb1));
  for (; i < dim; ++i) {
    dot += a[i] * b[i];
    na += a[i] * a[i];
    nb += b[i] * b[i];
  }
  if (na == 0.f || nb == 0.f) return 1.f;
  return static_cast<float>(
      1.0 - dot / (std::sqrt(static_cast<double>(na)) * std::sqrt(static_cast<double>(nb))));
}

}  // namespace vecdb

#else  // not aarch64: no NEON, forward to scalar

namespace vecdb {

float l2_sq_neon(const float* a, const float* b, size_t dim) { return l2_sq_scalar(a, b, dim); }
float neg_dot_neon(const float* a, const float* b, size_t dim) { return neg_dot_scalar(a, b, dim); }
float cosine_dist_neon(const float* a, const float* b, size_t dim) {
  return cosine_dist_scalar(a, b, dim);
}

}  // namespace vecdb

#endif
