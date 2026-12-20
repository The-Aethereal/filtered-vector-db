#!/usr/bin/env bash
# SIFT100k HNSW parameter sweep: graph_diag over M x efC, ef list swept, one JSON per cell.
# Usage: scripts/param_sweep.sh [out_dir]      (default: results/param_sweep)
# Env:   BIN=build/release/graph_diag  DATA_DIR=data  QUERIES=1000
#        MS="8 16 32"  EFCS="100 200 400"  EFS=10,20,50,100,200,400
#        SNAP_DIR=dir   also save a snapshot per cell (reuse later with --load-snapshot)
#        FORCE=1        redo cells whose JSON already exists (default: skip, so it can resume)
# Rough cost on a 7.6 GB laptop: 100k x 128 floats = 51 MB + graph, so RSS stays < 300 MB;
# build time grows with M and efC (the M=32/efC=400 cell is the slowest, a few minutes).
set -euo pipefail
cd "$(dirname "$0")/.."
OUT="${1:-results/param_sweep}"
BIN="${BIN:-build/release/graph_diag}"
DATA_DIR="${DATA_DIR:-data}"
QUERIES="${QUERIES:-1000}"
MS="${MS:-8 16 32}"
EFCS="${EFCS:-100 200 400}"
EFS="${EFS:-10,20,50,100,200,400}"

[[ -x "$BIN" ]] || { echo "param_sweep: $BIN not found; build the release preset first" >&2; exit 1; }
[[ -f "$DATA_DIR/sift/sift_base.fvecs" ]] || { echo "param_sweep: $DATA_DIR/sift/sift_base.fvecs missing (scripts/fetch_sift.sh)" >&2; exit 1; }
mkdir -p "$OUT"
[[ -n "${SNAP_DIR:-}" ]] && mkdir -p "$SNAP_DIR"

for M in $MS; do
  for EFC in $EFCS; do
    JSON="$OUT/sift100k_M${M}_efc${EFC}.json"
    if [[ -s "$JSON" && -z "${FORCE:-}" ]]; then
      echo "skip M=$M efC=$EFC (exists: $JSON)"; continue
    fi
    echo "=== M=$M efC=$EFC ==="
    extra=()
    [[ -n "${SNAP_DIR:-}" ]] && extra+=(--save-snapshot "$SNAP_DIR/sift100k_M${M}_efc${EFC}")
    "$BIN" --dataset sift100k --data-dir "$DATA_DIR" --M "$M" --efc "$EFC" \
           --queries "$QUERIES" --ef "$EFS" --out "$JSON" "${extra[@]}" \
      | tee "$OUT/sift100k_M${M}_efc${EFC}.log"
  done
done
echo "done. Next: python3 scripts/plot_param_sweep.py $OUT"
