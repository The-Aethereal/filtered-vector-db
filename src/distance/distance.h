// Distance kernels. Day 2: scalar only. Day 10 adds AVX2+FMA and cosine; Day 11 runtime dispatch
// (done).
#pragma once

#include <cstddef>

namespace vecdb {

using DistFn = float (*)(const float* a, const float* b, size_t dim);
enum class Metric { L2, InnerProduct, Cosine };
enum class SimdLevel { Scalar, AVX2, NEON };

constexpr const char* metric_name(Metric m) {
  return m == Metric::L2 ? "l2" : m == Metric::InnerProduct ? "ip" : "cosine";
}

// Best level this CPU supports (AVX2 needs avx2+fma on x86-64; NEON on aarch64; else Scalar). The env var
// VECDB_SIMD=scalar forces Scalar. Read on every call.
SimdLevel detect_simd();
const char* simd_name(SimdLevel);    // "scalar" | "avx2" | "neon"
DistFn l2_sq(SimdLevel);             // squared L2 for ranking; Euclidean distance = sqrt(l2_sq)
DistFn neg_dot(SimdLevel);           // -dot(a, b), so smaller is closer
DistFn cosine_dist(SimdLevel);       // 1 - cos(a, b); 1.0 if either vector has zero norm
DistFn dist_for(Metric, SimdLevel);  // L2 -> l2_sq, InnerProduct -> neg_dot, Cosine -> cosine_dist

float l2_sq_scalar(const float* a, const float* b, size_t dim);
float neg_dot_scalar(const float* a, const float* b, size_t dim);
float cosine_dist_scalar(const float* a, const float* b, size_t dim);

}  // namespace vecdb
