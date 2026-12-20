// ARM NEON kernels (internal; callers go through l2_sq/neg_dot/cosine_dist(SimdLevel)).
// On non-aarch64 targets these forward to the scalar kernels.
#pragma once

#include <cstddef>

namespace vecdb {

float l2_sq_neon(const float* a, const float* b, size_t dim);
float neg_dot_neon(const float* a, const float* b, size_t dim);
float cosine_dist_neon(const float* a, const float* b, size_t dim);

}  // namespace vecdb
