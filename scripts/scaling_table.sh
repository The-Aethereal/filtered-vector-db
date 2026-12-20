#!/usr/bin/env bash
# Day 16 unfiltered scaling: graph_diag on SIFT prefixes N = 1k, 10k, 100k, 1M (custom:<N>), one
# results JSON each (build seconds, peak RSS, recall@10 and QPS per ef). Then plot_scaling.py.
# Optional hnswlib overlay: HNSWLIB=1 also runs scripts/hnswlib_ref.py on each N.
#   scripts/scaling_table.sh [build-dir]            # default build/release
#   NS="1000 10000" M=16 EFC=200 QUERIES=1000 scripts/scaling_table.sh
# Pin to one core for final numbers, e.g.:  taskset -c 2 scripts/scaling_table.sh
set -euo pipefail
cd "$(dirname "$0")/.."
B="${1:-build/release}"
NS="${NS:-1000 10000 100000 1000000}"
M="${M:-16}"
EFC="${EFC:-200}"
EF="${EF:-10,50,100,200}"
QUERIES="${QUERIES:-1000}"
OUT="${OUT:-results/scaling}"
[ -x "$B/graph_diag" ] || { echo "missing $B/graph_diag (cmake --preset release && cmake --build --preset release)" >&2; exit 1; }
mkdir -p "$OUT"
for n in $NS; do
  echo "== graph_diag custom:$n"
  "$B/graph_diag" --dataset "custom:$n" --M "$M" --efc "$EFC" --ef "$EF" --queries "$QUERIES" \
    --out "$OUT/ours_n${n}.json"
  if [ "${HNSWLIB:-0}" = 1 ]; then
    echo "== hnswlib custom:$n"
    python3 scripts/hnswlib_ref.py --dataset "custom:$n" --M "$M" --efc "$EFC" --ef "$EF" \
      --queries "$QUERIES" --out "$OUT/hnswlib_n${n}.json"
  fi
done
python3 scripts/plot_scaling.py --dir "$OUT"
