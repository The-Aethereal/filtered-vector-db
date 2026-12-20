#include "vecdb/c_api.h"

#include <charconv>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <vector>

#include "vecdb/db.h"

struct vecdb_handle {
  std::unique_ptr<vecdb::VecDB> db;
  vecdb::Schema schema;
  uint32_t dim = 0;
};

namespace {

thread_local std::string g_error;

void SetError(const std::string& m) { g_error = m; }
void SetError(const vecdb::Status& s) { g_error = s.ToString(); }

std::string_view Trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
  return s;
}

// TODO: switch to meta/filter_parse once it lands; this accepts only "attr=value".
vecdb::Result<vecdb::FilterExpr> ParseFilter(const vecdb_handle& h, const char* text) {
  if (text == nullptr) return vecdb::FilterExpr{vecdb::True{}};
  std::string_view s = Trim(text);
  if (s.empty()) return vecdb::FilterExpr{vecdb::True{}};
  const size_t eq = s.find('=');
  if (eq == std::string_view::npos) {
    return vecdb::Status::InvalidArgument("filter must be empty or attr=value");
  }
  const std::string_view name = Trim(s.substr(0, eq));
  const std::string_view val = Trim(s.substr(eq + 1));
  uint32_t v = 0;
  const auto [p, ec] = std::from_chars(val.data(), val.data() + val.size(), v);
  if (val.empty() || ec != std::errc() || p != val.data() + val.size()) {
    return vecdb::Status::InvalidArgument("filter value must be an unsigned integer");
  }
  for (size_t i = 0; i < h.schema.attrs.size(); ++i) {
    if (h.schema.attrs[i] == name) {
      return vecdb::FilterExpr{vecdb::Eq{static_cast<vecdb::AttrId>(i), v}};
    }
  }
  return vecdb::Status::InvalidArgument("unknown attribute in filter: " + std::string(name));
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
    switch (sync) {
      case VECDB_SYNC_EVERY_RECORD:
        o.sync = vecdb::SyncPolicy::EveryRecord;
        break;
      case VECDB_SYNC_EVERY_N:
        o.sync = vecdb::SyncPolicy::EveryN;
        break;
      case VECDB_SYNC_NONE:
        o.sync = vecdb::SyncPolicy::None;
        break;
      default:
        SetError("vecdb_open: bad sync policy");
        return nullptr;
    }
    auto r = vecdb::VecDB::Open(o);
    if (vecdb::is_error(r)) {
      SetError(std::get<vecdb::Status>(r));
      return nullptr;
    }
    auto* h = new vecdb_handle;
    h->db = std::get<std::unique_ptr<vecdb::VecDB>>(std::move(r));
    h->schema = o.schema;
    h->dim = dim;
    g_error.clear();
    return h;
  } catch (const std::exception& e) {
    SetError(std::string("vecdb_open: ") + e.what());
    return nullptr;
  }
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
    const vecdb::Status s = h->db->Insert(id, std::span<const float>(vec, h->dim), attrs);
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
  try {
    if (h == nullptr || q == nullptr || (k > 0 && (out_ids == nullptr || out_dists == nullptr))) {
      SetError("vecdb_search: invalid argument");
      return -1;
    }
    if (strategy < VECDB_STRATEGY_PRE || strategy > VECDB_STRATEGY_AUTO) {
      SetError("vecdb_search: bad strategy");
      return -1;
    }
    auto f = ParseFilter(*h, filter);
    if (vecdb::is_error(f)) {
      SetError(std::get<vecdb::Status>(f));
      return -1;
    }
    static constexpr vecdb::Strategy kMap[] = {
        vecdb::Strategy::Pre, vecdb::Strategy::Post, vecdb::Strategy::TraverseStrict,
        vecdb::Strategy::TraversePermissive, vecdb::Strategy::Auto};
    auto r = h->db->Search(std::span<const float>(q, h->dim), k, std::get<vecdb::FilterExpr>(f),
                           kMap[strategy]);
    if (vecdb::is_error(r)) {
      SetError(std::get<vecdb::Status>(r));
      return -1;
    }
    const auto& hits = std::get<std::vector<std::pair<vecdb::VecId, float>>>(r);
    const size_t n = hits.size() < k ? hits.size() : k;
    for (size_t i = 0; i < n; ++i) {
      out_ids[i] = hits[i].first;
      out_dists[i] = hits[i].second;
    }
    g_error.clear();
    return static_cast<int>(n);
  } catch (const std::exception& e) {
    SetError(std::string("vecdb_search: ") + e.what());
    return -1;
  }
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
