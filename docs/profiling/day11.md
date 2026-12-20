# Day 11 A: runtime SIMD dispatch, end-to-end QPS (scalar vs AVX2)

`detect_simd()` picks AVX2 when the CPU has avx2 and fma, else scalar. `VECDB_SIMD=scalar`
forces scalar for benchmarking (`avx2` is never forced past detection). Every tool writes the
level it used in the JSON `"simd"` field. Results are not bit-identical (FMA rounds once);
compare recall, not ids.

Run on the laptop (release preset, same index both times):

    VECDB_SIMD=scalar ./build/release/bench_filtered --dataset sift100k --regime indep --t 1 \
        --strategy permissive --M 16 --efc 200 --ef 100 --queries 1000
    ./build/release/bench_filtered --dataset sift100k --regime indep --t 1 \
        --strategy permissive --M 16 --efc 200 --ef 100 --queries 1000

Compare `qps` and `recall`, and check `"simd"` in the two results/*.json files. The build time
line ("built HNSW ...") also shows the build-side speedup. Repeat 3 times and take the median.

Graph-only view on SIFT1M (use a snapshot so the build is not repeated):

    VECDB_SIMD=scalar ./build/release/graph_diag --dataset sift1m --load-snapshot snaps/snap-00000000000000000000.bin
    ./build/release/graph_diag --dataset sift1m --load-snapshot snaps/snap-00000000000000000000.bin

Optional: `perf stat -e instructions,cycles,cache-misses <command>` before and after.

| run | simd | build s | qps | recall@10 |
|---|---|---|---|---|
| sift100k indep t=1 | scalar | | | |
| sift100k indep t=1 | avx2 | | | |
