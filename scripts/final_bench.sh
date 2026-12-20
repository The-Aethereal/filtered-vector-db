#!/usr/bin/env bash
# Day 16 final benchmarks: bench_filtered over strategies x regimes x t x ef x repetitions.
# Output: results/final/<date>/<dataset>_<strategy>_<regime>_t<t>[_ef<ef>]_r<rep>.json + meta.json
# Usage: scripts/final_bench.sh [--sift1m] [--no-sift100k] [--dry-run]
# Env knobs: BIN (build/release/bench_filtered) DATA_DIR (data) QUERIES (10000) REPS (5, min 3)
#            EFS ("16 32 64 128 256 512"; the full 12-value sweep is in final-outputs.md)
#            STRATEGIES, REGIMES, TS, CORE (pin to this core; default: first core of NUMA node 0)
#            DATE (today) OUTDIR
# Notes: bench_filtered has no --seed/--warmup flags: the HNSW build is deterministic (fixed seed in
# HnswParams) and queries are the fixed sift_query.fvecs prefix. Warm-up = one discarded run per
# (dataset, strategy) before timing (fills page cache). 'auto' is attempted and skipped if the binary
# does not know it yet. Each invocation rebuilds the index (bench_filtered limitation).
set -u
cd "$(dirname "$0")/.."
BIN=${BIN:-build/release/bench_filtered}
DATA_DIR=${DATA_DIR:-data}
QUERIES=${QUERIES:-10000}
REPS=${REPS:-5}
EFS=${EFS:-"16 32 64 128 256 512"}
STRATEGIES=${STRATEGIES:-"brute pre post strict permissive auto"}
REGIMES=${REGIMES:-"indep corr anti"}
TS=${TS:-"1 10 100 500 1000"}
DATE=${DATE:-$(date +%F)}
OUTDIR=${OUTDIR:-results/final/$DATE}
DATASETS=(sift100k); DRY=0
for a in "$@"; do
  case $a in
    --sift1m) DATASETS+=(sift1m) ;;
    --no-sift100k) DATASETS=("${DATASETS[@]/sift100k}") ;;
    --dry-run) DRY=1 ;;
    -h|--help) sed -n 2,14p "$0"; exit 0 ;;
    *) echo "unknown flag $a" >&2; exit 2 ;;
  esac
done
if [ "$REPS" -lt 3 ]; then echo "REPS must be >= 3" >&2; exit 2; fi
[ "$DRY" = 1 ] || [ -x "$BIN" ] || { echo "missing $BIN (build first)" >&2; exit 2; }
mkdir -p "$OUTDIR"

# Pin to one core on NUMA node 0 when possible.
CORE=${CORE:-}
if [ -z "$CORE" ] && command -v numactl >/dev/null; then
  CORE=$(numactl -H 2>/dev/null | sed -n 's/^node 0 cpus: *\([0-9]*\).*/\1/p' | head -1)
fi
PIN=()
if command -v numactl >/dev/null && [ -n "$CORE" ]; then PIN=(numactl --physcpubind="$CORE" --membind=0)
elif command -v taskset >/dev/null && [ -n "$CORE" ]; then PIN=(taskset -c "$CORE"); fi
LOAD=$(cut -d' ' -f1 /proc/loadavg 2>/dev/null || echo unknown)
cat > "$OUTDIR/meta.json" <<JSON
{"date": "$DATE", "commit": "$(git rev-parse --short HEAD 2>/dev/null)", "host": "$(hostname)",
 "core": "${CORE:-unpinned}", "pinned": $([ ${#PIN[@]} -gt 0 ] && echo true || echo false),
 "loadavg_at_start": "$LOAD", "queries": $QUERIES, "reps": $REPS, "efs": "$EFS",
 "datasets": "${DATASETS[*]}", "note": "single thread; warm-up = one discarded run per dataset/strategy"}
JSON
[ "$LOAD" != unknown ] && awk -v l="$LOAD" 'BEGIN{if(l>1.5) print "WARNING: load average " l " - machine not idle" > "/dev/stderr"}'

run() {  # run <out> <args...>
  local out=$1; shift
  if [ "$DRY" = 1 ]; then echo "${PIN[*]:-} $BIN $* --out $out"; return 0; fi
  [ -s "$out" ] && return 0   # resumable
  "${PIN[@]}" "$BIN" "$@" --out "$out" > "$out.log" 2>&1 || { echo "FAILED/skipped: $out (see $out.log)" >&2; rm -f "$out"; return 1; }
}

for ds in "${DATASETS[@]}"; do
  [ -n "$ds" ] || continue
  for s in $STRATEGIES; do
    efs="$EFS"; [ "$s" = brute ] && efs="-"
    # warm-up: one discarded run
    if [ "$DRY" = 0 ]; then
      "${PIN[@]}" "$BIN" --data-dir "$DATA_DIR" --dataset "$ds" --strategy "$s" --regime indep --t 1000 \
        --queries "$QUERIES" --ef 64 --out "$OUTDIR/.warmup.json" >/dev/null 2>&1 || {
        echo "strategy $s unavailable on $ds, skipping" >&2; continue; }
      rm -f "$OUTDIR/.warmup.json"
    fi
    for r in $REGIMES; do for t in $TS; do for ef in $efs; do for rep in $(seq 1 "$REPS"); do
      f="$OUTDIR/${ds}_${s}_${r}_t${t}"; efarg=(); efarg2=()
      [ "$ef" != - ] && { f="${f}_ef${ef}"; efarg=(--ef "$ef"); }
      run "${f}_r${rep}.json" --data-dir "$DATA_DIR" --dataset "$ds" --strategy "$s" --regime "$r" \
        --t "$t" --queries "$QUERIES" --k 10 "${efarg[@]}"
    done; done; done; done
  done
done
echo "done: $OUTDIR  (next: python3 scripts/aggregate_results.py $OUTDIR)"
