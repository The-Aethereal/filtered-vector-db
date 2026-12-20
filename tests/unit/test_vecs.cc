#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

#include "io/vecs.h"

namespace fs = std::filesystem;
using vecdb::io::FloatVecs;
using vecdb::io::IntVecs;

namespace {

fs::path tmp_file(const std::string& name) {
  return fs::temp_directory_path() / ("vecdb_test_" + name);
}

// Writes records of 4-byte values; dims[i] is the dim written for record i.
template <class T>
void write_vecs(const fs::path& p, const std::vector<std::vector<T>>& rows,
                std::vector<int32_t> dims = {}) {
  std::ofstream f(p, std::ios::binary);
  for (size_t i = 0; i < rows.size(); ++i) {
    int32_t d = dims.empty() ? static_cast<int32_t>(rows[i].size()) : dims[i];
    char b[4];
    std::memcpy(b, &d, 4);
    f.write(b, 4);
    for (T v : rows[i]) {
      std::memcpy(b, &v, 4);
      f.write(b, 4);
    }
  }
}

}  // namespace

TEST(Vecs, ReadsFloatVectors) {
  auto p = tmp_file("a.fvecs");
  write_vecs<float>(p, {{1.f, 2.f, 3.f}, {4.f, 5.5f, -6.f}});
  FloatVecs v;
  std::string err;
  ASSERT_TRUE(vecdb::io::read_fvecs(p.string(), &v, &err)) << err;
  EXPECT_EQ(v.dim, 3u);
  EXPECT_EQ(v.n, 2u);
  EXPECT_FLOAT_EQ(v.row(1)[1], 5.5f);
  EXPECT_FLOAT_EQ(v.row(1)[2], -6.f);
  fs::remove(p);
}

TEST(Vecs, ReadsIntVectorsAndPrefix) {
  auto p = tmp_file("b.ivecs");
  write_vecs<int32_t>(p, {{7, 8}, {9, 10}, {11, 12}});
  IntVecs v;
  ASSERT_TRUE(vecdb::io::read_ivecs(p.string(), &v, nullptr, 2));
  EXPECT_EQ(v.n, 2u);
  EXPECT_EQ(v.row(1)[0], 9);
  fs::remove(p);
}

TEST(Vecs, RejectsTruncatedFile) {
  auto p = tmp_file("c.fvecs");
  write_vecs<float>(p, {{1.f, 2.f, 3.f}, {4.f, 5.f, 6.f}});
  fs::resize_file(p, fs::file_size(p) - 2);
  FloatVecs v;
  std::string err;
  EXPECT_FALSE(vecdb::io::read_fvecs(p.string(), &v, &err));
  EXPECT_NE(err.find("multiple"), std::string::npos) << err;
  fs::remove(p);
}

TEST(Vecs, RejectsMixedDimensions) {
  auto p = tmp_file("d.fvecs");
  // Second record claims dim 2 but has the same byte size as dim 3 would need: detected per record.
  write_vecs<float>(p, {{1.f, 2.f, 3.f}, {4.f, 5.f, 6.f}}, {3, 2});
  FloatVecs v;
  std::string err;
  EXPECT_FALSE(vecdb::io::read_fvecs(p.string(), &v, &err));
  fs::remove(p);
}

TEST(Vecs, RejectsMissingAndEmptyFiles) {
  FloatVecs v;
  EXPECT_FALSE(vecdb::io::read_fvecs("/nonexistent/x.fvecs", &v));
  auto p = tmp_file("e.fvecs");
  std::ofstream(p).close();
  EXPECT_FALSE(vecdb::io::read_fvecs(p.string(), &v));
  fs::remove(p);
}

// Day 1 B "Done when": loads SIFT1M base (1,000,000 x 128) and queries (10,000 x 128).
// Runs only if the data exists: set VECDB_DATA (default: <repo>/data). Compare the printed
// first vector with:  python3 -c "import numpy as
// n;a=n.fromfile('data/sift/sift_base.fvecs','<i4',129);print(a[1:9].view('<f4'))"
TEST(Vecs, LoadsSift1M) {
  const char* env = std::getenv("VECDB_DATA");
  fs::path dir = env ? fs::path(env) : fs::path(VECDB_SOURCE_DIR) / "data";
  fs::path base = dir / "sift" / "sift_base.fvecs";
  if (!fs::exists(base)) GTEST_SKIP() << "no SIFT data at " << base;
  FloatVecs b, q;
  std::string err;
  ASSERT_TRUE(vecdb::io::read_fvecs(base.string(), &b, &err)) << err;
  ASSERT_TRUE(vecdb::io::read_fvecs((dir / "sift" / "sift_query.fvecs").string(), &q, &err)) << err;
  EXPECT_EQ(b.n, 1'000'000u);
  EXPECT_EQ(b.dim, 128u);
  EXPECT_EQ(q.n, 10'000u);
  EXPECT_EQ(q.dim, 128u);
  std::printf("first base vector [0..8): ");
  for (int i = 0; i < 8; ++i) std::printf("%g ", b.row(0)[i]);
  std::printf("\n");
}
