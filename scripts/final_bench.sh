#!/usr/bin/env bash
# Day 16 final benchmarks. Per dataset: build the index ONCE (graph_diag --save-snapshot), then one
# bench_filtered run per strategy that loads the snapshot and covers every (regime, t, ef) point,
# REPS repetitions each, after a warm-up pass. Pinned to one core. Resumable (skips finished files).
#   scripts/final_bench.sh [--sift1m] [--no-sift100k] [--dry-run]
# Env: B (build/release)  QUERIES (1000)  REPS (3)  EFS (16,32,64,128,256,512)  CORE (2)
#      STRATEGIES ("brute pre post strict permissive auto")  REGIMES (indep,corr,anti)
#      TS (1,10,100,500,1000)  OUT (results/final/<date>)
# sift1m needs data/derived/sift1m (scripts/make_derived.sh sift1m) first.
# Then: python3 scripts/aggregate_results.py results/final/<date>
set -euo pipefail
cd "$(dirname "$0")/.."
B=${B:-build/release}; QUERIES=${QUERIES:-1000}; REPS=${REPS:-3}; CORE=${CORE:-2}
EFS=${EFS:-16,32,64,128,256,512}; REGIMES=${REGIMES:-indep,corr,anti}; TS=${TS:-1,10,100,500,1000}
STRATEGIES=${STRATEGIES:-"brute pre post strict permissive auto"}
OUT=${OUT:-results/final/$(date +%F)}
DATASETS=(sift100k); DRY=0
for a in "$@"; do
  case "$a" in
    --sift1m) DATASETS+=(sift1m) ;;
    --no-sift100k) DATASETS=("${DATASETS[@]/sift100k}") ;;
    --dry-run) DRY=1 ;;
    *) echo "unknown option $a" >&2; exit 2 ;;
  esac
done
PIN=(); command -v taskset >/dev/null && PIN=(taskset -c "$CORE")
run() { echo "+ $*"; [ "$DRY" = 1 ] || "${PIN[@]}" "$@"; }
mkdir -p "$OUT"
LOAD=$(cut -d' ' -f1 /proc/loadavg 2>/dev/null || echo "?")
awk -v l="$LOAD" 'BEGIN { if (l + 0 > 1.5) print "WARNING: load average " l " > 1.5: close other work for clean numbers" }'
cat >"$OUT/meta.json" <<JSON
{"date": "$(date -Is)", "commit": "$(git rev-parse --short HEAD)", "host": "$(hostname)",
 "core": "$CORE", "loadavg_at_start": "$LOAD", "queries": $QUERIES, "reps": $REPS,
 "efs": "$EFS", "regimes": "$REGIMES", "ts": "$TS", "strategies": "$STRATEGIES"}
JSON
for ds in "${DATASETS[@]}"; do
  [ -n "$ds" ] || continue
  snapdir="snaps/$ds"; snap="$snapdir/snap-00000000000000000000.bin"
  mkdir -p "$snapdir"
  if [ ! -f "$snap" ]; then
    run "$B/graph_diag" --dataset "$ds" --M 16 --efc 200 --ef 100 --queries "$QUERIES" \
      --save-snapshot "$snapdir" --out "$OUT/${ds}_unfiltered_graph_diag.json"
  fi
  for s in $STRATEGIES; do
    f="$OUT/${ds}_${s}_r${REPS}.json"
    [ -f "$f" ] && { echo "skip $f"; continue; }
    efs="$EFS"; [ "$s" = brute ] || [ "$s" = pre ] && efs=100   # ef does not affect exact search
    if [ "$s" = brute ]; then
      run "$B/bench_filtered" --dataset "$ds" --strategy brute --regime "$REGIMES" --t "$TS" \
        --queries "$QUERIES" --reps "$REPS" --out "$f"
    else
      run "$B/bench_filtered" --dataset "$ds" --strategy "$s" --load-snapshot "$snap" \
        --regime "$REGIMES" --t "$TS" --ef "$efs" --reps "$REPS" --warmup --queries "$QUERIES" \
        --out "$f"
    fi
  done
done
echo "done: $OUT   (python3 scripts/aggregate_results.py $OUT)"
