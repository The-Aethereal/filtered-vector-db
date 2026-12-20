#include "query/planner.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace vecdb {

double Planner::MeanDegree(const HnswIndex& idx) { return MeanDegreeSampled(idx, idx.size()); }

double Planner::MeanDegreeSampled(const HnswIndex& idx, size_t max_nodes) {
  const size_t n = idx.size();
  if (n == 0 || max_nodes == 0) return 0;
  const size_t cnt = std::min(n, max_nodes);
  double sum = 0;
  for (size_t i = 0; i < cnt; ++i) {
    const auto id = static_cast<NodeId>(i * n / cnt);
    sum += static_cast<double>(idx.neighbors(id, 0).size());
  }
  return sum / static_cast<double>(cnt);
}

PlanDecision Planner::Plan(size_t card, size_t n, size_t k, size_t ef) const {
  PlanDecision p;
  const double dn = static_cast<double>(std::max<size_t>(n, 1));
  const double c = static_cast<double>(card);
  p.s = c / dn;
  const double sd = p.s * d_;
  auto num = [](double x) {
    char b[32];
    std::snprintf(b, sizeof b, "%.3g", x);
    return std::string(b);
  };
  const double pre_cutoff = std::max(cfg_.pre_frac * dn, static_cast<double>(k));
  if (card == 0 || c <= pre_cutoff) {
    p.strategy = Strategy::Pre;
    p.est_cost = c;
    p.reason = "|S|=" + std::to_string(card) + " <= pre cutoff " + num(pre_cutoff) +
               ": scan the filtered set";
  } else if (p.s >= cfg_.post_min_s) {
    p.strategy = Strategy::Post;
    p.est_cost = d_ * std::min(2048.0, std::max(static_cast<double>(ef),
                                                cfg_.alpha * static_cast<double>(k) / p.s));
    p.reason = "s=" + num(p.s) + " >= " + num(cfg_.post_min_s) + ": unfiltered search, then filter";
  } else if (sd >= cfg_.strict_min_sd) {
    p.strategy = Strategy::TraverseStrict;
    p.est_cost = d_ * static_cast<double>(ef);
    p.reason =
        "s*d=" + num(sd) + " >= " + num(cfg_.strict_min_sd) + ": filtered subgraph stays connected";
  } else {
    p.strategy = Strategy::TraversePermissive;
    p.budget = 2 * static_cast<uint64_t>(card);
    p.est_cost = std::min(c * 2.0, d_ * static_cast<double>(ef) / std::max(p.s, 1e-9));
    p.reason = "s*d=" + num(sd) + " < " + num(cfg_.strict_min_sd) +
               ": permissive traversal, budget 2|S|, Pre fallback";
  }
  return p;
}

}  // namespace vecdb
