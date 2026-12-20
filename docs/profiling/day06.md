# Profiling, Day 6 (B): HNSW build + search

## 1. Instruction profile (callgrind, cloud dev box) — draft
`valgrind --tool=callgrind ./build/release/graph_diag --synthetic 10000 --dim 128 --efc 200 --queries 500 --ef 100 --no-recall`
(Gaussian 10k×128, M=16, efC=200; build + 500 searches; 43.4 G instructions.)

| # | Function | Ir share | Note |
|---|---|---|---|
| 1 | `l2_sq_scalar` | 90.2 % | distance computations; SIMD target (Day 11) |
| 2 | `HnswIndex::search_layer` (own code) | 1.8 % | loop + visited checks |
| 3 | `priority_queue` push/pop in `search_layer` | ~3.6 % | candidate / result heaps (stl_heap.h, types.h `operator<`) |
| 4 | `std::vector` access in `search_layer` | 0.9 % | neighbour list reads |
| 5 | `HnswIndex::select_heuristic` | 0.6 % | Alg. 4 (its distances are counted in #1) |

Takeaway: ~90 % of instructions are in the distance function, so SIMD (Day 11) is the big lever;
heaps are next. Instruction counts are not time: cache misses (random neighbour-vector loads) are
only visible with hardware counters, below.

## 2. Hardware counters (perf, B's laptop, SIFT100k) — pending
Commands: see docs/status/B.md (Next). Fill in: IPC, cache-miss rate, top-5 from `perf report`,
flame graph file name.
