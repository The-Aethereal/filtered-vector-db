#include "query/cost_table.h"

#include <algorithm>
#include <cmath>

namespace vecdb {
namespace {
#include "query/cost_table.inc"

constexpr Strategy kOrder[4] = {Strategy::Pre, Strategy::Post, Strategy::TraverseStrict,
                                Strategy::TraversePermissive};

int row_of(Strategy st) {
  for (int i = 0; i < 4; ++i)
    if (kOrder[i] == st) return i;
  return 0;  // Auto -> Pre
}

double interp(const double* ys, double s) {
  const double ls = s > 0 ? std::log10(std::min(s, 1.0)) : kCostLogS[0];
  if (ls <= kCostLogS[0]) return ys[0];
  if (ls >= kCostLogS[kCostGrid - 1]) return ys[kCostGrid - 1];
  int i = 1;
  while (i < kCostGrid - 1 && ls > kCostLogS[i]) ++i;
  const double w = (ls - kCostLogS[i - 1]) / (kCostLogS[i] - kCostLogS[i - 1]);
  return ys[i - 1] + w * (ys[i] - ys[i - 1]);
}
}  // namespace

bool cost_table_is_placeholder() { return kCostTablePlaceholder; }

double table_us(Strategy st, double s) { return interp(kCostUs[row_of(st)], s); }
double table_recall(Strategy st, double s) { return interp(kCostRecall[row_of(st)], s); }

Strategy best_by_table(double s, double min_recall) {
  if (!(s > 0)) return Strategy::Pre;
  Strategy best = Strategy::Pre;
  double best_us = 0;
  bool have = false;
  for (Strategy st : kOrder) {
    if (table_recall(st, s) < min_recall) continue;
    const double u = table_us(st, s);
    if (!have || u < best_us) {
      best = st;
      best_us = u;
      have = true;
    }
  }
  return best;
}

}  // namespace vecdb
