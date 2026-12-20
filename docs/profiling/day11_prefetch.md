# Day 11 · A: software prefetch in HNSW search

Prefetches are pure hints (`__builtin_prefetch`, compiled out on non-GCC/Clang). They do not change
the visit order or any output.

What is prefetched, in `HnswIndex::search_layer` and the filtered level-0 search
(`search_level0_filtered`):

- After popping candidate `c`, the neighbour list (count + ids) of the new heap top, which is
  usually the next candidate to be expanded.
- The vectors of the next `kPrefetchAhead` (= 4) neighbours of `c` that are not yet visited, kept
  4 ahead of the distance loop. Each vector: first 4 cache lines (256 B); the hardware prefetcher
  follows for longer vectors.

Visited bits are only read (never marked) for the hint, so visiting is unchanged.

## Benchmark (on the laptop, before/after)

    # build Release at the commit before day11-A, then at day11-A, and run each time:
    graph_diag --dataset sift100k --efc 200 --ef 10,50,100,200
    # compare QPS at each ef; recall and dist_comps must be identical.
    # optionally: perf stat -e cache-misses,instructions,cycles <same command>

Tune `kPrefetchAhead` (2, 4, 8) in `src/index/hnsw.h` if the gain is small.
