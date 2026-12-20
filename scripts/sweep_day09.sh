#!/usr/bin/env bash
# Day 9 sweep on SIFT100k: 4 strategies x t in {1,10,100,500,1000} x regimes {indep,corr}, 1000
# queries, then graph_diag --components for the same t's. Writes results/day09_*.json.
# One bench_filtered process per (strategy, regime) builds HNSW once and runs all five t's.
# Needs data/derived/sift100k (scripts/gen_attrs.py + ground_truth.py) and a release build.
#   scripts/sweep_day09.sh [build-dir]      # default build/release
set -euo pipefail
cd "$(dirname "$0")/.."
B="${1:-build/release}"
DATASET="${DATASET:-sift100k}"
TS="1,10,100,500,1000"
QUERIES="${QUERIES:-1000}"
mkdir -p results
for bin in bench_filtered graph_diag; do
  [ -x "$B/$bin" ] || { echo "missing $B/$bin (cmake --preset release && cmake --build --preset release)" >&2; exit 1; }
done
for regime in indep corr; do
  for strat in pre post strict permissive; do
    echo "== bench_filtered $strat $regime"
    "$B/bench_filtered" --dataset "$DATASET" --regime "$regime" --strategy "$strat" --t "$TS" \
      --queries "$QUERIES" --M 16 --efc 200 --ef 100 --out "results/day09_${strat}_${regime}.json"
  done
  echo "== graph_diag --components $regime"
  "$B/graph_diag" --dataset "$DATASET" --components --regime "$regime" --t "$TS" --queries 20 \
    --M 16 --efc 200 --out "results/day09_components_${regime}.json"
done
python3 scripts/plot_day09.py
