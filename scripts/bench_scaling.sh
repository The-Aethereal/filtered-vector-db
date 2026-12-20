#!/usr/bin/env bash
# Thread scaling + WAL sync-policy benchmarks, defaults sized for a laptop (8 threads max).
#   scripts/bench_scaling.sh [build_dir]        env: DATASET=sift100k SYNC_DIR=~/bench_sync_tmp
# SYNC_DIR must be on a local disk (under WSL: inside ~, never /mnt/c).
# On a NUMA cluster node prefix with:  numactl --cpunodebind=0 --membind=0 scripts/bench_scaling.sh
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD="${1:-build/release}"
DATASET="${DATASET:-sift100k}"
SYNC_DIR="${SYNC_DIR:-$HOME/bench_sync_tmp}"
THREADS="${THREADS:-1,2,4,8}"
mkdir -p results
for b in bench_threads bench_sync; do
  [ -x "$BUILD/$b" ] || { echo "missing $BUILD/$b (build it first)" >&2; exit 1; }
done
"$BUILD/bench_threads" --dataset "$DATASET" --threads "$THREADS" --queries 1000 --reps 5 --ef 100
"$BUILD/bench_sync" --dir "$SYNC_DIR" --n 5000 --dim 128 \
  --out "results/$(date +%F)_bench_sync.json" --note "${SYNC_NOTE:-local disk}"
