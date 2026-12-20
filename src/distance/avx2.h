// AVX2+FMA kernels (internal; callers go through l2_sq/neg_dot/cosine_dist(SimdLevel)).
// On non-x86-64 targets these forward to the scalar kernels.
#pragma once

#include <cstddef>

namespace vecdb {

float l2_sq_avx2(const float* a, const float* b, size_t dim);
float neg_dot_avx2(const float* a, const float* b, size_t dim);
float cosine_dist_avx2(const float* a, const float* b, size_t dim);

}  // namespace vecdb
