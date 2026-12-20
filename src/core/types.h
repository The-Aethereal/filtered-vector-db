#pragma once

#include <cstdint>

namespace vecdb {

using VecId = uint64_t;   // external id, chosen by the user
using NodeId = uint32_t;  // internal dense id = row in every array

struct Neighbor {
  NodeId id;
  float dist;
};

// Total order used everywhere (heaps, sorting, tests): by distance, ties by NodeId.
inline bool operator<(const Neighbor& a, const Neighbor& b) {
  return a.dist < b.dist || (a.dist == b.dist && a.id < b.id);
}

}  // namespace vecdb

namespace vecdb {
inline bool operator>(const Neighbor& a, const Neighbor& b) { return b < a; }
}  // namespace vecdb
