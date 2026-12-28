#include <gtest/gtest.h>
#include <stdlib.h>

#include <filesystem>
#include <string>
#include <vector>

#include "vecdb/c_api.h"

namespace fs = std::filesystem;

namespace {

constexpr uint32_t kDim = 4;

std::string TempDir(const char* name) {
  const fs::path p = fs::temp_directory_path() / (std::string("vecdb_capi_") + name);
  fs::remove_all(p);
  fs::create_directories(p);
  return p.string();
}

void InsertAll(vecdb_handle* h) {
  for (uint32_t i = 0; i < 50; ++i) {
    const float v[kDim] = {static_cast<float>(i), 0.f, 0.f, 0.f};
    const uint16_t a = 0;
    const uint32_t val = i % 2;
    ASSERT_EQ(vecdb_insert(h, i, v, 1, &a, &val), 0) << vecdb_last_error();
  }
}

}  // namespace

TEST(CApi, InsertSearchFilterReopen) {
  const std::string dir = TempDir("basic");
  const char* names[] = {"parity"};
  vecdb_handle* h = vecdb_open(dir.c_str(), kDim, 1, names, VECDB_METRIC_L2, VECDB_SYNC_NONE);
  ASSERT_NE(h, nullptr) << vecdb_last_error();
  InsertAll(h);

  const float q[kDim] = {10.2f, 0.f, 0.f, 0.f};
  uint64_t ids[3];
  float d[3];
  ASSERT_EQ(vecdb_search(h, q, 3, nullptr, VECDB_STRATEGY_AUTO, ids, d), 3) << vecdb_last_error();
  EXPECT_EQ(ids[0], 10u);
  ASSERT_EQ(vecdb_search(h, q, 3, "parity=1", VECDB_STRATEGY_PRE, ids, d), 3);
  EXPECT_EQ(ids[0], 11u);
  for (int i = 0; i < 3; ++i) EXPECT_EQ(ids[i] % 2, 1u);

  ASSERT_EQ(vecdb_remove(h, 10), 0);
  ASSERT_EQ(vecdb_search(h, q, 1, "", VECDB_STRATEGY_AUTO, ids, d), 1);
  EXPECT_NE(ids[0], 10u);
  ASSERT_EQ(vecdb_checkpoint(h), 0) << vecdb_last_error();
  vecdb_close(h);

  h = vecdb_open(dir.c_str(), kDim, 1, names, VECDB_METRIC_L2, VECDB_SYNC_NONE);
  ASSERT_NE(h, nullptr) << vecdb_last_error();
  ASSERT_EQ(vecdb_search(h, q, 1, nullptr, VECDB_STRATEGY_AUTO, ids, d), 1);
  EXPECT_EQ(ids[0], 11u);  // 10 was removed; 11 is nearer to 10.2 than 9
  vecdb_close(h);
}

TEST(CApi, OpenExistingNeedsOnlyTheDirectory) {
  const std::string dir = TempDir("existing");
  EXPECT_EQ(vecdb_open_existing(dir.c_str(), VECDB_SYNC_NONE), nullptr);  // nothing there yet
  EXPECT_STRNE(vecdb_last_error(), "");
  const char* names[] = {"parity", "size"};
  vecdb_handle* h = vecdb_open(dir.c_str(), kDim, 2, names, VECDB_METRIC_COSINE, VECDB_SYNC_NONE);
  ASSERT_NE(h, nullptr) << vecdb_last_error();
  vecdb_close(h);

  h = vecdb_open_existing(dir.c_str(), VECDB_SYNC_NONE);
  ASSERT_NE(h, nullptr) << vecdb_last_error();
  vecdb_settings s;
  ASSERT_EQ(vecdb_get_settings(h, &s), 0);
  EXPECT_EQ(s.dim, kDim);
  EXPECT_EQ(s.metric, VECDB_METRIC_COSINE);
  EXPECT_EQ(s.n_attrs, 2u);
  EXPECT_EQ(s.m, 16u);
  EXPECT_EQ(s.m0, 32u);
  EXPECT_EQ(s.ef_construction, 200u);
  EXPECT_EQ(s.normalized, 0);
  EXPECT_STREQ(vecdb_attr_name(h, 1), "size");
  EXPECT_EQ(vecdb_attr_name(h, 2), nullptr);
  EXPECT_NE(vecdb_get_settings(h, nullptr), 0);
  EXPECT_EQ(vecdb_open_existing(nullptr, 0), nullptr);
  EXPECT_EQ(vecdb_open_existing(dir.c_str(), 9), nullptr);
  vecdb_close(h);
}

TEST(CApi, SearchStatsEfAndVectors) {
  const std::string dir = TempDir("stats");
  const char* names[] = {"parity"};
  vecdb_handle* h = vecdb_open(dir.c_str(), kDim, 1, names, VECDB_METRIC_L2, VECDB_SYNC_NONE);
  ASSERT_NE(h, nullptr) << vecdb_last_error();
  InsertAll(h);
  ASSERT_EQ(vecdb_remove(h, 4), 0);
  const float q[kDim] = {10.2f, 0.f, 0.f, 0.f};
  uint64_t ids[3];
  float d[3];
  vecdb_search_stats st;
  for (int s = VECDB_STRATEGY_PRE; s <= VECDB_STRATEGY_PERMISSIVE; ++s) {
    ASSERT_EQ(vecdb_search_ex(h, q, 3, "parity = 0", s, 20, ids, d, &st), 3) << vecdb_last_error();
    EXPECT_EQ(st.strategy, s);
    EXPECT_EQ(st.passing, 24u);
    EXPECT_GT(st.dist_comps, 0u);
    EXPECT_GE(st.ms, 0.0);
  }
  ASSERT_EQ(vecdb_search_ex(h, q, 3, "parity = 7", VECDB_STRATEGY_AUTO, 0, ids, d, &st), 0);
  EXPECT_EQ(st.strategy, VECDB_STRATEGY_AUTO);  // nothing ran
  EXPECT_EQ(st.passing, 0u);
  EXPECT_EQ(vecdb_search_ex(h, q, 3, nullptr, VECDB_STRATEGY_AUTO, 0, ids, d, nullptr), 3);
  EXPECT_EQ(vecdb_search_ex(h, q, UINT32_MAX, nullptr, VECDB_STRATEGY_AUTO, 0, ids, d, &st), -1);
  float v[kDim];
  ASSERT_EQ(vecdb_get_vector(h, 9, v), 0);
  EXPECT_EQ(v[0], 9.f);
  EXPECT_NE(vecdb_get_vector(h, 4, v), 0);  // deleted
  vecdb_stats s;
  ASSERT_EQ(vecdb_get_stats(h, &s), 0);
  EXPECT_EQ(s.live, 49u);
  EXPECT_EQ(s.deleted, 1u);
  EXPECT_NE(vecdb_get_stats(nullptr, &s), 0);
  EXPECT_NE(vecdb_get_vector(nullptr, 1, v), 0);
  vecdb_close(h);
}

TEST(CApi, OptionsBatchAndCompact) {
  const std::string dir = TempDir("options");
  const char* names[] = {"parity", "size"};
  vecdb_options o;
  vecdb_options_init(&o);
  EXPECT_EQ(o.checkpoint_every, 10000u);
  EXPECT_EQ(vecdb_open_with(dir.c_str(), &o), nullptr);  // dim 0 and nothing there
  o.dim = kDim;
  o.n_attrs = 2;
  o.attr_names = names;
  o.sync = VECDB_SYNC_NONE;
  o.m = 6;
  vecdb_handle* h = vecdb_open_with(dir.c_str(), &o);
  ASSERT_NE(h, nullptr) << vecdb_last_error();
  vecdb_settings s;
  ASSERT_EQ(vecdb_get_settings(h, &s), 0);
  EXPECT_EQ(s.m, 6u);
  EXPECT_EQ(s.m0, 12u);

  const uint64_t ids[] = {1, 2, 3};
  const float vecs[3 * kDim] = {1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0};
  const uint32_t counts[] = {2, 0, 1}, values[] = {1, 5, 9};
  const uint16_t attr_ids[] = {0, 1, 1};
  ASSERT_EQ(vecdb_insert_batch(h, 3, ids, vecs, counts, attr_ids, values), 0) << vecdb_last_error();
  uint64_t got[3];
  float d[3];
  EXPECT_EQ(vecdb_search(h, vecs, 3, "size = 9", VECDB_STRATEGY_AUTO, got, d), 1);
  EXPECT_EQ(got[0], 3u);
  EXPECT_EQ(vecdb_search(h, vecs, 3, "parity = 1 AND size = 5", VECDB_STRATEGY_AUTO, got, d), 1);
  EXPECT_NE(vecdb_insert_batch(h, 1, ids, vecs, nullptr, nullptr, nullptr), 0);  // id 1 exists
  EXPECT_NE(std::string(vecdb_last_error()).find("item 0"), std::string::npos);
  EXPECT_NE(vecdb_insert_batch(h, 1, nullptr, vecs, nullptr, nullptr, nullptr), 0);
  EXPECT_NE(vecdb_insert_batch(h, 3, ids, vecs, counts, nullptr, nullptr), 0);
  EXPECT_EQ(vecdb_insert_batch(h, 0, nullptr, nullptr, nullptr, nullptr, nullptr), 0);

  ASSERT_EQ(vecdb_remove(h, 2), 0);
  vecdb_stats st;
  ASSERT_EQ(vecdb_get_stats(h, &st), 0);
  EXPECT_EQ(st.deleted, 1u);
  EXPECT_EQ(st.log_records, 4u);
  EXPECT_EQ(st.maintenance_ok, 1);
  ASSERT_EQ(vecdb_compact(h), 0) << vecdb_last_error();
  ASSERT_EQ(vecdb_get_stats(h, &st), 0);
  EXPECT_EQ(st.deleted, 0u);
  EXPECT_EQ(st.log_records, 0u);
  EXPECT_NE(vecdb_compact(nullptr), 0);
  EXPECT_NE(vecdb_checkpoint(nullptr), 0);
  vecdb_close(h);
}

TEST(CApi, CompoundFilters) {
  const std::string dir = TempDir("filters");
  const char* names[] = {"parity"};
  vecdb_handle* h = vecdb_open(dir.c_str(), kDim, 1, names, VECDB_METRIC_L2, VECDB_SYNC_NONE);
  ASSERT_NE(h, nullptr) << vecdb_last_error();
  InsertAll(h);
  const float q[kDim] = {0.f, 0.f, 0.f, 0.f};
  uint64_t ids[50];
  float d[50];
  EXPECT_EQ(vecdb_search(h, q, 50, "parity BETWEEN 0 AND 1", VECDB_STRATEGY_AUTO, ids, d), 50);
  EXPECT_EQ(vecdb_search(h, q, 50, "NOT parity = 1", VECDB_STRATEGY_AUTO, ids, d), 25);
  EXPECT_EQ(vecdb_search(h, q, 50, "parity = 0 OR parity IN [1, 9]", VECDB_STRATEGY_AUTO, ids, d),
            50);
  EXPECT_EQ(vecdb_search(h, q, 50, "parity = 0 AND parity = 1", VECDB_STRATEGY_AUTO, ids, d), 0);
  EXPECT_EQ(vecdb_search(h, q, 50, "parity >", VECDB_STRATEGY_AUTO, ids, d), -1);
  EXPECT_STRNE(vecdb_last_error(), "");
  vecdb_close(h);
}

TEST(CApi, Errors) {
  const std::string dir = TempDir("errors");
  const char* names[] = {"a"};
  EXPECT_EQ(vecdb_open(nullptr, kDim, 1, names, 0, 0), nullptr);
  EXPECT_STRNE(vecdb_last_error(), "");
  EXPECT_EQ(vecdb_open(dir.c_str(), kDim, 1, names, 99, 0), nullptr);
  vecdb_handle* h = vecdb_open(dir.c_str(), kDim, 1, names, VECDB_METRIC_L2, VECDB_SYNC_NONE);
  ASSERT_NE(h, nullptr);
  const float v[kDim] = {1, 2, 3, 4};
  EXPECT_EQ(vecdb_insert(h, 1, v, 0, nullptr, nullptr), 0);
  EXPECT_NE(vecdb_insert(h, 1, v, 0, nullptr, nullptr), 0);  // duplicate
  EXPECT_NE(vecdb_remove(h, 999), 0);
  uint64_t id;
  float dist;
  EXPECT_EQ(vecdb_search(h, v, 1, "nope=1", 4, &id, &dist), -1);
  EXPECT_EQ(vecdb_search(h, v, 1, "a=x", 4, &id, &dist), -1);
  EXPECT_EQ(vecdb_search(h, v, 1, "garbage", 4, &id, &dist), -1);
  EXPECT_EQ(vecdb_search(h, v, 1, nullptr, 42, &id, &dist), -1);
  vecdb_close(h);
  vecdb_close(nullptr);
}
