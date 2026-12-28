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

bool Planner::PreWithoutProbe(size_t card, size_t k, size_t ef) const {
  return static_cast<double>(card) <=
         std::max(static_cast<double>(k), static_cast<double>(ef) * d_);
}

PlanDecision Planner::Plan(size_t card, size_t n, size_t k, size_t ef, double local_s) const {
  PlanDecision p;
  const double dn = static_cast<double>(std::max<size_t>(n, 1));
  const double c = static_cast<double>(card);
  const double walk = static_cast<double>(ef) * d_;  // ~ DCs of one graph search
  const bool probed = local_s >= 0;
  p.s = c / dn;
  const double s_eff = probed ? local_s : p.s;
  // What Post would ask the graph for, as in search_filtered.
  const double post_ef = std::min(
      2048.0, std::max(static_cast<double>(ef), cfg_.alpha * static_cast<double>(k) / p.s));
  auto num = [](double x) {
    char b[32];
    std::snprintf(b, sizeof b, "%.3g", x);
    return std::string(b);
  };
  auto pre = [&](const std::string& why) {
    p.strategy = Strategy::Pre;
    p.est_cost = c;
    p.reason = why;
  };
  if (card == 0 || c <= std::max(static_cast<double>(k), walk)) {
    pre("|S|=" + std::to_string(card) + " <= ef*d=" + num(walk) + ": scan the filtered set");
  } else if (p.s >= cfg_.post_min_s && (!probed || local_s >= p.s / 2)) {
    p.strategy = Strategy::Post;
    p.est_cost = d_ * post_ef;
    p.reason = "s=" + num(p.s) + " >= " + num(cfg_.post_min_s) + ": unfiltered search, then filter";
  } else if (probed && local_s < cfg_.anti_ratio * p.s) {
    pre("local s=" + num(local_s) + " << s=" + num(p.s) +
        ": anti-correlated, the graph near q has no passing nodes");
  } else if (s_eff * d_ >= cfg_.strict_min_sd &&
             (!probed || local_s >= cfg_.strict_min_ratio * p.s)) {
    p.strategy = Strategy::TraverseStrict;
    p.est_cost = walk;
    p.reason = std::string(probed ? "local " : "") + "s*d=" + num(s_eff * d_) +
               " >= " + num(cfg_.strict_min_sd) + ": filtered subgraph connected near q";
  } else if (p.s >= cfg_.post_fallback_s && c > cfg_.scan_speedup * d_ * post_ef) {
    p.strategy = Strategy::Post;
    p.est_cost = d_ * post_ef;
    p.reason =
        "s=" + num(p.s) + ": post-filter costs less than scanning |S|=" + std::to_string(card);
  } else if (c <= cfg_.pre_scan_factor * walk) {
    pre("|S|=" + std::to_string(card) + " <= " + num(cfg_.pre_scan_factor) +
        "*ef*d: a sequential scan beats a sparse graph walk");
  } else {
    p.strategy = Strategy::TraversePermissive;
    p.budget = std::max<uint64_t>(1, static_cast<uint64_t>(card) / 2);
    p.est_cost = static_cast<double>(p.budget);
    p.reason = "s*d=" + num(s_eff * d_) + " < " + num(cfg_.strict_min_sd) +
               ": permissive traversal, budget |S|/2, Pre fallback";
  }
  return p;
}

}  // namespace vecdb
