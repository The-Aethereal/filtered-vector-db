#!/usr/bin/env bash
# Day 13/14 sweep on one dataset: 5 strategies (pre post strict permissive auto) x 3 regimes
# (indep corr anti) x t in {1,10,100,500,1000}, 1000 queries, ef=100. The index is built ONCE
# (graph_diag --save-snapshot) and every bench_filtered run loads that snapshot.
# Output: results/day13/<dataset>_<strategy>.json (+ the snapshot in snaps/<dataset>/).
#   scripts/sweep_day13.sh [build-dir]       env: DATASET=sift100k QUERIES=1000 EF=100 REPS=1
# Then: python3 scripts/fit_cost.py --results results/day13   (planner cost table)
set -euo pipefail
cd "$(dirname "$0")/.."
B="${1:-build/release}"
DATASET="${DATASET:-sift100k}"
QUERIES="${QUERIES:-1000}"
EF="${EF:-100}"
REPS="${REPS:-1}"
TS="1,10,100,500,1000"
OUT="results/day13"
SNAPDIR="snaps/$DATASET"
for bin in bench_filtered graph_diag; do
  [ -x "$B/$bin" ] || { echo "missing $B/$bin (./scripts/check.sh release)" >&2; exit 1; }
done
mkdir -p "$OUT" "$SNAPDIR"
SNAP="$SNAPDIR/snap-00000000000000000000.bin"
if [ ! -f "$SNAP" ]; then
  echo "== build + save snapshot ($DATASET, M=16 efC=200)"
  "$B/graph_diag" --dataset "$DATASET" --M 16 --efc 200 --no-recall --ef 100 --save-snapshot "$SNAPDIR"
fi
for strat in pre post strict permissive auto; do
  f="$OUT/${DATASET}_${strat}.json"
  if [ -f "$f" ]; then echo "== skip $strat (exists)"; continue; fi
  echo "== bench_filtered $strat"
  "$B/bench_filtered" --dataset "$DATASET" --load-snapshot "$SNAP" --strategy "$strat" \
    --regime indep,corr,anti --t "$TS" --ef "$EF" --reps "$REPS" --warmup \
    --queries "$QUERIES" --out "$f"
done
echo "done: $OUT"
