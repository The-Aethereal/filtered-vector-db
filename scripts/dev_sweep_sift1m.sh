#!/usr/bin/env bash
# SIFT1M development sweep: bench_filtered, all strategies x {indep,corr,anti} x t, 1000 queries.
#
# IMPORTANT (checked against tools/bench_filtered.cc): bench_filtered takes ONE --regime, ONE --t
# and ONE --ef per run, and builds HNSW inside every run for post/strict/permissive. It has no
# --load-snapshot (only graph_diag does). So the number of HNSW builds is
#   (#graph strategies) x (#regimes) x (#t) x (#ef)       -- printed by DRY_RUN=1.
# Each 1M build (M=16, efC=200) is minutes; keep T_LIST/EF_LIST small on the laptop, or first add
# comma lists + snapshot loading to bench_filtered (follow-up) to build once per strategy.
#
# Usage: scripts/dev_sweep_sift1m.sh [out_dir]       (default: results/dev_sweep_sift1m)
# Env:   BIN=build/release/bench_filtered  DATA_DIR=data  QUERIES=1000  M=16  EFC=200
#        STRATEGIES="pre post strict permissive"   REGIMES="indep corr anti"
#        T_LIST="10 100 500"    EF_LIST="64"        (full plan: EF_LIST="16 32 64 128 256 512")
#        DRY_RUN=1  print plan + estimates only     FORCE=1  redo existing JSONs
#        BUILD_MIN=8  assumed minutes per 1M build  (used for the time estimate only)
# Memory estimate (7.6 GB laptop): base 512 MB + HNSW(M=16, M0=32: ~(32+16*0.07)*4 B + level/lock
# overhead ~ 160-250 MB) + attrs 4 MB + GT/queries < 100 MB  =>  ~1 GB per process. Run
# sequentially (as this script does); never in parallel. Nothing near the 7.6 GB limit.
set -euo pipefail
cd "$(dirname "$0")/.."
OUT="${1:-results/dev_sweep_sift1m}"
BIN="${BIN:-build/release/bench_filtered}"
DATA_DIR="${DATA_DIR:-data}"
QUERIES="${QUERIES:-1000}"
M="${M:-16}"; EFC="${EFC:-200}"
STRATEGIES="${STRATEGIES:-pre post strict permissive}"
REGIMES="${REGIMES:-indep corr anti}"
T_LIST="${T_LIST:-10 100 500}"
EF_LIST="${EF_LIST:-64}"
BUILD_MIN="${BUILD_MIN:-8}"

nt=$(wc -w <<<"$T_LIST"); nr=$(wc -w <<<"$REGIMES"); ne=$(wc -w <<<"$EF_LIST")
builds=0; runs=0
for S in $STRATEGIES; do
  runs=$((runs + nr * nt * ne))
  [[ "$S" == "pre" ]] || builds=$((builds + nr * nt * ne))
done
echo "plan: $runs runs, $builds HNSW builds (~${BUILD_MIN} min each => ~$((builds * BUILD_MIN / 60)) h $((builds * BUILD_MIN % 60)) min build time), ~1 GB RSS per process"
if [[ -n "${DRY_RUN:-}" ]]; then exit 0; fi

[[ -x "$BIN" ]] || { echo "dev_sweep: $BIN not found; build the release preset first" >&2; exit 1; }
for f in sift_base.fvecs sift_query.fvecs; do
  [[ -f "$DATA_DIR/sift/$f" ]] || { echo "dev_sweep: $DATA_DIR/sift/$f missing" >&2; exit 1; }
done
[[ -f "$DATA_DIR/derived/sift1m/attrs.ivecs" ]] \
  || { echo "dev_sweep: $DATA_DIR/derived/sift1m/attrs.ivecs missing; run gen_attrs.py and ground_truth.py --dataset sift1m first" >&2; exit 1; }
TIMER=(); [[ -x /usr/bin/time ]] && TIMER=(/usr/bin/time -f "wall %e s, peak RSS %M KB")
mkdir -p "$OUT"

fail=0
for S in $STRATEGIES; do
  for R in $REGIMES; do
    for T in $T_LIST; do
      for EF in $EF_LIST; do
        JSON="$OUT/sift1m_${S}_${R}_t${T}_ef${EF}.json"
        if [[ -s "$JSON" && -z "${FORCE:-}" ]]; then echo "skip $JSON"; continue; fi
        echo "=== $S $R t=$T ef=$EF ==="
        "${TIMER[@]}" \
          "$BIN" --dataset sift1m --data-dir "$DATA_DIR" --strategy "$S" --regime "$R" \
                 --t "$T" --ef "$EF" --M "$M" --efc "$EFC" --queries "$QUERIES" --out "$JSON" \
          2>&1 | tee "${JSON%.json}.log" || { echo "FAILED: $S $R t=$T ef=$EF" >&2; fail=1; }
      done
    done
  done
done
exit $fail
