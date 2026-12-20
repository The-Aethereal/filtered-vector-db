#include "distance/avx2.h"

#include "distance/distance.h"

#if defined(__x86_64__)

#include <immintrin.h>

#include <cmath>

// Only this file uses AVX2/FMA, via the target attribute, so the rest of the binary still runs on
// CPUs without them. Callers must check the CPU first (Day 11 dispatch).
#define VECDB_AVX2 __attribute__((target("avx2,fma")))

namespace vecdb {
namespace {

VECDB_AVX2 inline float hsum(__m256 v) {
  __m128 s = _mm_add_ps(_mm256_castps256_ps128(v), _mm256_extractf128_ps(v, 1));
  s = _mm_add_ps(s, _mm_movehl_ps(s, s));
  s = _mm_add_ss(s, _mm_shuffle_ps(s, s, 1));
  return _mm_cvtss_f32(s);
}

}  // namespace

VECDB_AVX2 float l2_sq_avx2(const float* a, const float* b, size_t dim) {
  __m256 s0 = _mm256_setzero_ps(), s1 = s0, s2 = s0, s3 = s0;
  size_t i = 0;
  for (; i + 32 <= dim; i += 32) {
    const __m256 d0 = _mm256_sub_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i));
    const __m256 d1 = _mm256_sub_ps(_mm256_loadu_ps(a + i + 8), _mm256_loadu_ps(b + i + 8));
    const __m256 d2 = _mm256_sub_ps(_mm256_loadu_ps(a + i + 16), _mm256_loadu_ps(b + i + 16));
    const __m256 d3 = _mm256_sub_ps(_mm256_loadu_ps(a + i + 24), _mm256_loadu_ps(b + i + 24));
    s0 = _mm256_fmadd_ps(d0, d0, s0);
    s1 = _mm256_fmadd_ps(d1, d1, s1);
    s2 = _mm256_fmadd_ps(d2, d2, s2);
    s3 = _mm256_fmadd_ps(d3, d3, s3);
  }
  for (; i + 8 <= dim; i += 8) {
    const __m256 d = _mm256_sub_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i));
    s0 = _mm256_fmadd_ps(d, d, s0);
  }
  float s = hsum(_mm256_add_ps(_mm256_add_ps(s0, s1), _mm256_add_ps(s2, s3)));
  for (; i < dim; ++i) {
    const float d = a[i] - b[i];
    s += d * d;
  }
  return s;
}

VECDB_AVX2 float neg_dot_avx2(const float* a, const float* b, size_t dim) {
  __m256 s0 = _mm256_setzero_ps(), s1 = s0, s2 = s0, s3 = s0;
  size_t i = 0;
  for (; i + 32 <= dim; i += 32) {
    s0 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), s0);
    s1 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i + 8), _mm256_loadu_ps(b + i + 8), s1);
    s2 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i + 16), _mm256_loadu_ps(b + i + 16), s2);
    s3 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i + 24), _mm256_loadu_ps(b + i + 24), s3);
  }
  for (; i + 8 <= dim; i += 8)
    s0 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), s0);
  float s = hsum(_mm256_add_ps(_mm256_add_ps(s0, s1), _mm256_add_ps(s2, s3)));
  for (; i < dim; ++i) s += a[i] * b[i];
  return -s;
}

// Single pass: dot, |a|^2 and |b|^2 together (3 accumulators per 8-wide step, unrolled by 2).
VECDB_AVX2 float cosine_dist_avx2(const float* a, const float* b, size_t dim) {
  __m256 d0 = _mm256_setzero_ps(), d1 = d0, na0 = d0, na1 = d0, nb0 = d0, nb1 = d0;
  size_t i = 0;
  for (; i + 16 <= dim; i += 16) {
    const __m256 a0 = _mm256_loadu_ps(a + i), b0 = _mm256_loadu_ps(b + i);
    const __m256 a1 = _mm256_loadu_ps(a + i + 8), b1 = _mm256_loadu_ps(b + i + 8);
    d0 = _mm256_fmadd_ps(a0, b0, d0);
    d1 = _mm256_fmadd_ps(a1, b1, d1);
    na0 = _mm256_fmadd_ps(a0, a0, na0);
    na1 = _mm256_fmadd_ps(a1, a1, na1);
    nb0 = _mm256_fmadd_ps(b0, b0, nb0);
    nb1 = _mm256_fmadd_ps(b1, b1, nb1);
  }
  for (; i + 8 <= dim; i += 8) {
    const __m256 av = _mm256_loadu_ps(a + i), bv = _mm256_loadu_ps(b + i);
    d0 = _mm256_fmadd_ps(av, bv, d0);
    na0 = _mm256_fmadd_ps(av, av, na0);
    nb0 = _mm256_fmadd_ps(bv, bv, nb0);
  }
  float dot = hsum(_mm256_add_ps(d0, d1));
  float na = hsum(_mm256_add_ps(na0, na1));
  float nb = hsum(_mm256_add_ps(nb0, nb1));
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

#else  // not x86-64: no AVX2, forward to scalar

namespace vecdb {

float l2_sq_avx2(const float* a, const float* b, size_t dim) { return l2_sq_scalar(a, b, dim); }
float neg_dot_avx2(const float* a, const float* b, size_t dim) { return neg_dot_scalar(a, b, dim); }
float cosine_dist_avx2(const float* a, const float* b, size_t dim) {
  return cosine_dist_scalar(a, b, dim);
}

}  // namespace vecdb

#endif
