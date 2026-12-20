// Benchmark filters from docs/data.md (indep / corr / anti × t). Harness code, not the engine's
// filter module.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "io/vecs.h"

namespace vecdb::eval {

enum class Regime { None, Indep, Corr, Anti };

inline Regime parse_regime(const std::string& s) {
  if (s == "indep") return Regime::Indep;
  if (s == "corr") return Regime::Corr;
  if (s == "anti") return Regime::Anti;
  return Regime::None;
}

// Per-query pass mask over base vectors (1 byte per vector: simple and fast enough for the
// harness). attrs: N×4 (sel, category, day, cluster_id). query_clusters: Q×k ranking, nearest
// first. nclusters: how many clusters the filter uses for this query (cluster regimes only).
// n: number of base vectors (attrs may be empty when r == None).
inline std::vector<uint8_t> build_mask(Regime r, uint32_t t, size_t n, const io::IntVecs& attrs,
                                       const int32_t* query_cluster_row, uint32_t n_clusters_total,
                                       int32_t nclusters) {
  std::vector<uint8_t> pass(n, 1);
  if (r == Regime::None) return pass;
  if (attrs.n != n) return std::vector<uint8_t>(n, 0);  // caller bug: attrs must cover every vector
  if (r == Regime::Indep) {
    for (size_t i = 0; i < n; ++i) pass[i] = attrs.row(i)[0] < static_cast<int32_t>(t) ? 1 : 0;
    return pass;
  }
  std::vector<uint8_t> allowed(n_clusters_total, 0);
  for (int32_t j = 0; j < nclusters; ++j) {
    const uint32_t rank = r == Regime::Corr ? static_cast<uint32_t>(j)
                                            : n_clusters_total - 1 - static_cast<uint32_t>(j);
    allowed[static_cast<size_t>(query_cluster_row[rank])] = 1;
  }
  for (size_t i = 0; i < n; ++i) pass[i] = allowed[static_cast<size_t>(attrs.row(i)[3])];
  return pass;
}

}  // namespace vecdb::eval
