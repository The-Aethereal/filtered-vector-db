// fvecs / ivecs reader (TEXMEX format used by SIFT and GIST).
// Each record: int32 dim (little-endian), then dim values (float32 for fvecs, int32 for ivecs).
// No header, no compression. All records in one file must have the same dim.
#pragma once

#include <bit>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

namespace vecdb::io {

static_assert(std::endian::native == std::endian::little,
              "vecs reader assumes a little-endian machine");

template <class T>
struct VecArray {
  uint32_t dim = 0;
  size_t n = 0;
  std::vector<T> data;  // row-major: vector i starts at data[i * dim]
  const T* row(size_t i) const { return data.data() + i * dim; }
};

using FloatVecs = VecArray<float>;
using IntVecs = VecArray<int32_t>;

namespace detail {

template <class T>
bool read_vecs(const std::string& path, VecArray<T>* out, std::string* err, size_t max_n) {
  static_assert(sizeof(T) == 4);
  auto fail = [&](const std::string& msg) {
    if (err) *err = path + ": " + msg;
    return false;
  };
  std::ifstream f(path, std::ios::binary | std::ios::ate);
  if (!f) return fail("cannot open");
  const auto file_size = static_cast<uint64_t>(f.tellg());
  f.seekg(0);
  if (file_size == 0) return fail("empty file");
  if (file_size < 4) return fail("file shorter than one dimension field");

  int32_t dim_raw = 0;
  char hdr[4];
  f.read(hdr, 4);
  std::memcpy(&dim_raw, hdr, 4);
  if (dim_raw <= 0 || dim_raw > 1'000'000) return fail("bad dimension " + std::to_string(dim_raw));
  const auto dim = static_cast<uint32_t>(dim_raw);
  const uint64_t rec_bytes = 4 + uint64_t{dim} * 4;
  if (file_size % rec_bytes != 0)
    return fail("size " + std::to_string(file_size) + " is not a multiple of record size " +
                std::to_string(rec_bytes) + " (truncated or mixed dimensions)");

  const uint64_t total = file_size / rec_bytes;
  const uint64_t n = total < max_n ? total : max_n;
  out->dim = dim;
  out->n = static_cast<size_t>(n);
  out->data.assign(static_cast<size_t>(n) * dim, T{});

  std::vector<char> buf(static_cast<size_t>(rec_bytes));
  f.seekg(0);
  for (uint64_t i = 0; i < n; ++i) {
    if (!f.read(buf.data(), static_cast<std::streamsize>(rec_bytes)))
      return fail("read error at record " + std::to_string(i));
    int32_t d = 0;
    std::memcpy(&d, buf.data(), 4);
    if (d != dim_raw)
      return fail("record " + std::to_string(i) + " has dim " + std::to_string(d) + ", expected " +
                  std::to_string(dim));
    // memcpy, not a pointer cast: avoids strict-aliasing UB.
    std::memcpy(out->data.data() + i * dim, buf.data() + 4, size_t{dim} * 4);
  }
  return true;
}

}  // namespace detail

// Reads up to max_n vectors (default: all). Returns false and sets *err on any problem.
inline bool read_fvecs(const std::string& path, FloatVecs* out, std::string* err = nullptr,
                       size_t max_n = std::numeric_limits<size_t>::max()) {
  return detail::read_vecs(path, out, err, max_n);
}

inline bool read_ivecs(const std::string& path, IntVecs* out, std::string* err = nullptr,
                       size_t max_n = std::numeric_limits<size_t>::max()) {
  return detail::read_vecs(path, out, err, max_n);
}

}  // namespace vecdb::io
