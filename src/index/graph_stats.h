// Level-0 graph diagnostics for a passing set S (Day 9): connected components (union-find, edge
// direction ignored), directed reachability (BFS along out-edges), mean degrees. Used by
// graph_diag --components and its tests. mask[i] != 0 means node i passes.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/types.h"
#include "index/hnsw.h"

namespace vecdb {

struct ComponentStats {
  size_t passing = 0;     // |S|
  size_t components = 0;  // connected components of the level-0 graph induced on S
  size_t largest = 0;     // size of the biggest one
  size_t singletons = 0;  // components of size 1
};

// Union-find over level-0 edges u->v with both endpoints in S (undirected).
ComponentStats passing_components(const HnswIndex& idx, const std::vector<uint8_t>& mask);

// Number of passing nodes reached by BFS along level-0 out-edges from `entry`. Only passing nodes
// are visited (strict-traversal semantics); the entry itself is always expanded, and counted only
// if it passes.
size_t reachable_passing(const HnswIndex& idx, const std::vector<uint8_t>& mask, NodeId entry);

// Mean level-0 out-degree over all nodes (d-bar).
double mean_degree0(const HnswIndex& idx);

// Mean number of passing level-0 out-neighbours, over passing nodes (0 if S is empty).
double mean_passing_neighbors(const HnswIndex& idx, const std::vector<uint8_t>& mask);

// The level-0 node that a search for q starts from: greedy descent (ef = 1) through the upper
// layers from the global entry point.
NodeId level0_entry(const HnswIndex& idx, const float* q);

}  // namespace vecdb
