#include "vecdb/c_api.h"

#include <algorithm>
#include <chrono>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include "meta/filter_parse.h"
#include "vecdb/db.h"

struct vecdb_handle {
  std::unique_ptr<vecdb::VecDB> db;
  const vecdb::Schema& schema() const { return db->settings().schema; }
  uint32_t dim() const { return db->settings().dim; }
};

namespace {

thread_local std::string g_error;

void SetError(const std::string& m) { g_error = m; }
void SetError(const vecdb::Status& s) { g_error = s.ToString(); }

vecdb::Result<vecdb::FilterExpr> ParseFilterText(const vecdb_handle& h, const char* text) {
  return vecdb::ParseFilter(text == nullptr ? "" : text, h.schema());  // empty text = no filter
}

bool ToSync(int sync, vecdb::SyncPolicy* out) {
  switch (sync) {
    case VECDB_SYNC_EVERY_RECORD:
      *out = vecdb::SyncPolicy::EveryRecord;
      return true;
    case VECDB_SYNC_EVERY_N:
      *out = vecdb::SyncPolicy::EveryN;
      return true;
    case VECDB_SYNC_NONE:
      *out = vecdb::SyncPolicy::None;
      return true;
    default:
      return false;
  }
}

vecdb_handle* OpenHandle(const vecdb::Options& o) {
  auto r = vecdb::VecDB::Open(o);
  if (vecdb::is_error(r)) {
    SetError(std::get<vecdb::Status>(r));
    return nullptr;
  }
  auto h = std::make_unique<vecdb_handle>();
  h->db = std::get<std::unique_ptr<vecdb::VecDB>>(std::move(r));
  g_error.clear();
  return h.release();
}

}  // namespace

extern "C" {

vecdb_handle* vecdb_open(const char* dir, uint32_t dim, uint32_t n_attrs,
                         const char* const* attr_names, int metric, int sync) {
  try {
    if (dir == nullptr || dim == 0 || (n_attrs > 0 && attr_names == nullptr)) {
      SetError("vecdb_open: invalid argument");
      return nullptr;
    }
    vecdb::Options o;
    o.dir = dir;
    o.dim = dim;
    for (uint32_t i = 0; i < n_attrs; ++i) {
      if (attr_names[i] == nullptr) {
        SetError("vecdb_open: null attribute name");
        return nullptr;
      }
      o.schema.attrs.emplace_back(attr_names[i]);
    }
    switch (metric) {
      case VECDB_METRIC_L2:
        o.metric = vecdb::Metric::L2;
        break;
      case VECDB_METRIC_IP:
        o.metric = vecdb::Metric::InnerProduct;
        break;
      case VECDB_METRIC_COSINE:
        o.metric = vecdb::Metric::Cosine;
        break;
      default:
        SetError("vecdb_open: bad metric");
        return nullptr;
    }
    if (!ToSync(sync, &o.sync)) {
      SetError("vecdb_open: bad sync policy");
      return nullptr;
    }
    return OpenHandle(o);
  } catch (const std::exception& e) {
    SetError(std::string("vecdb_open: ") + e.what());
    return nullptr;
  }
}

vecdb_handle* vecdb_open_existing(const char* dir, int sync) {
  try {
    vecdb::Options o;
    if (dir == nullptr || !ToSync(sync, &o.sync)) {
      SetError("vecdb_open_existing: invalid argument");
      return nullptr;
    }
    o.dir = dir;
    return OpenHandle(o);
  } catch (const std::exception& e) {
    SetError(std::string("vecdb_open_existing: ") + e.what());
    return nullptr;
  }
}

int vecdb_get_settings(vecdb_handle* h, vecdb_settings* out) {
  if (h == nullptr || out == nullptr) {
    SetError("vecdb_get_settings: invalid argument");
    return 1;
  }
  const vecdb::Settings& s = h->db->settings();
  out->dim = s.dim;
  out->metric = static_cast<int>(s.metric);  // same numbers as VECDB_METRIC_*
  out->n_attrs = static_cast<uint32_t>(s.schema.attrs.size());
  out->m = s.hnsw.M;
  out->m0 = s.hnsw.M0;
  out->ef_construction = s.hnsw.ef_construction;
  out->normalized = s.normalized ? 1 : 0;
  return 0;
}

const char* vecdb_attr_name(vecdb_handle* h, uint32_t i) {
  if (h == nullptr || i >= h->schema().attrs.size()) return nullptr;
  return h->schema().attrs[i].c_str();
}

int vecdb_insert(vecdb_handle* h, uint64_t id, const float* vec, uint32_t n_attrs,
                 const uint16_t* attr_ids, const uint32_t* values) {
  try {
    if (h == nullptr || vec == nullptr ||
        (n_attrs > 0 && (attr_ids == nullptr || values == nullptr))) {
      SetError("vecdb_insert: invalid argument");
      return 1;
    }
    std::vector<vecdb::AttrValue> attrs;
    attrs.reserve(n_attrs);
    for (uint32_t i = 0; i < n_attrs; ++i) attrs.push_back({attr_ids[i], values[i]});
    const vecdb::Status s = h->db->Insert(id, std::span<const float>(vec, h->dim()), attrs);
    if (!s.ok()) {
      SetError(s);
      return 1;
    }
    g_error.clear();
    return 0;
  } catch (const std::exception& e) {
    SetError(std::string("vecdb_insert: ") + e.what());
    return 1;
  }
}

int vecdb_remove(vecdb_handle* h, uint64_t id) {
  try {
    if (h == nullptr) {
      SetError("vecdb_remove: null handle");
      return 1;
    }
    const vecdb::Status s = h->db->Remove(id);
    if (!s.ok()) {
      SetError(s);
      return 1;
    }
    g_error.clear();
    return 0;
  } catch (const std::exception& e) {
    SetError(std::string("vecdb_remove: ") + e.what());
    return 1;
  }
}

int vecdb_search(vecdb_handle* h, const float* q, uint32_t k, const char* filter, int strategy,
                 uint64_t* out_ids, float* out_dists) {
  return vecdb_search_ex(h, q, k, filter, strategy, 0, out_ids, out_dists, nullptr);
}

int vecdb_search_ex(vecdb_handle* h, const float* q, uint32_t k, const char* filter, int strategy,
                    uint32_t ef, uint64_t* out_ids, float* out_dists, vecdb_search_stats* stats) {
  try {
    if (h == nullptr || q == nullptr || (k > 0 && (out_ids == nullptr || out_dists == nullptr))) {
      SetError("vecdb_search: invalid argument");
      return -1;
    }
    if (strategy < VECDB_STRATEGY_PRE || strategy > VECDB_STRATEGY_AUTO) {
      SetError("vecdb_search: bad strategy");
      return -1;
    }
    if (k > INT32_MAX) {  // the count is returned as an int
      SetError("vecdb_search: k is too large");
      return -1;
    }
    const auto t0 = std::chrono::steady_clock::now();
    auto f = ParseFilterText(*h, filter);
    if (vecdb::is_error(f)) {
      SetError(std::get<vecdb::Status>(f));
      return -1;
    }
    static_assert(static_cast<int>(vecdb::Strategy::Pre) == VECDB_STRATEGY_PRE &&
                  static_cast<int>(vecdb::Strategy::Post) == VECDB_STRATEGY_POST &&
                  static_cast<int>(vecdb::Strategy::TraverseStrict) == VECDB_STRATEGY_STRICT &&
                  static_cast<int>(vecdb::Strategy::TraversePermissive) ==
                      VECDB_STRATEGY_PERMISSIVE &&
                  static_cast<int>(vecdb::Strategy::Auto) == VECDB_STRATEGY_AUTO);
    vecdb::SearchStats st;
    auto r = h->db->Search(std::span<const float>(q, h->dim()), k, std::get<vecdb::FilterExpr>(f),
                           static_cast<vecdb::Strategy>(strategy), &st, ef);
    if (vecdb::is_error(r)) {
      SetError(std::get<vecdb::Status>(r));
      return -1;
    }
    const auto& hits = std::get<std::vector<std::pair<vecdb::VecId, float>>>(r);
    for (size_t i = 0; i < hits.size(); ++i) {
      out_ids[i] = hits[i].first;
      out_dists[i] = hits[i].second;
    }
    if (stats != nullptr) {
      stats->strategy = static_cast<int>(st.strategy);
      stats->fallback = st.fallback ? 1 : 0;
      stats->dist_comps = st.dist_comps;
      stats->hops = st.hops;
      stats->visited = st.visited;
      stats->passing = st.passing;
      stats->ms =
          std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
    g_error.clear();
    return static_cast<int>(hits.size());
  } catch (const std::exception& e) {
    SetError(std::string("vecdb_search: ") + e.what());
    return -1;
  }
}

int vecdb_get_vector(vecdb_handle* h, uint64_t id, float* out) {
  try {
    if (h == nullptr || out == nullptr) {
      SetError("vecdb_get_vector: invalid argument");
      return 1;
    }
    auto r = h->db->GetVector(id);
    if (vecdb::is_error(r)) {
      SetError(std::get<vecdb::Status>(r));
      return 1;
    }
    const auto& v = std::get<std::vector<float>>(r);
    std::copy(v.begin(), v.end(), out);
    g_error.clear();
    return 0;
  } catch (const std::exception& e) {
    SetError(std::string("vecdb_get_vector: ") + e.what());
    return 1;
  }
}

int vecdb_get_stats(vecdb_handle* h, vecdb_stats* out) {
  if (h == nullptr || out == nullptr) {
    SetError("vecdb_get_stats: invalid argument");
    return 1;
  }
  const vecdb::DbStats s = h->db->stats();
  out->live = s.live;
  out->deleted = s.tombstones;
  return 0;
}

int vecdb_checkpoint(vecdb_handle* h) {
  try {
    if (h == nullptr) {
      SetError("vecdb_checkpoint: null handle");
      return 1;
    }
    const vecdb::Status s = h->db->Checkpoint();
    if (!s.ok()) {
      SetError(s);
      return 1;
    }
    g_error.clear();
    return 0;
  } catch (const std::exception& e) {
    SetError(std::string("vecdb_checkpoint: ") + e.what());
    return 1;
  }
}

void vecdb_close(vecdb_handle* h) { delete h; }

const char* vecdb_last_error(void) { return g_error.c_str(); }

}  // extern "C"
