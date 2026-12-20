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

## 2. Time profile (perf, B's laptop: i9-13900H, WSL2, SIFT100k M=16 efC=200, build + 1000 searches)
`perf record -g ./build/release/graph_diag --dataset sift100k --efc 200 --ef 100 --no-recall`
(131k samples; build 32.7 s, peak RSS 118 MiB.)

| # | Function | Time share |
|---|---|---|
| 1 | `l2_sq_scalar` | 80.25 % |
| 2 | `HnswIndex::search_layer` (heaps, visited checks, neighbour loads inlined) | 18.32 % |
| 3 | `HnswIndex::select_heuristic` | 0.42 % |
| 4 | `HnswIndex::add_backlink` | 0.21 % |
| 5 | `malloc` | 0.13 % |

**IPC / cache misses: not available.** WSL2 exposes no hardware counters (`perf stat` →
`<not supported>` for cycles, instructions, cache-references, cache-misses). Redo `perf stat` on a
native Linux machine or the cluster when reachable.

Reading it: distances are 80 % of time but 90 % of instructions, while `search_layer` is 18 % of
time but ~5 % of instructions, so `search_layer` runs at a much lower IPC: it waits on memory
(random neighbour lists and vectors). Levers: SIMD distances (Day 11), then prefetching the next
neighbours' vectors.
