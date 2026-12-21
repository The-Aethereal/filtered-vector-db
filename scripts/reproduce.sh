#!/usr/bin/env bash
# reproduce.sh - from a clean clone, reproduce the headline results with one command.
#
#   ./scripts/reproduce.sh              run everything, compare to results/reference/repro_reference.json
#   ./scripts/reproduce.sh --bless      same, then write the reference from this run (reference machine only)
#   ./scripts/reproduce.sh --skip-data  reuse existing data/ and data/derived (skip fetch + derived data)
#
# Env: DATASET (default sift100k)  QUERIES (default 200)  BUILD_DIR (default build/release)
#      REPRO_OUT (default results/repro/<date>_<commit>)  DATA_DIR (passed to fetch_sift.sh)
# Steps: env report, fetch, derived data, release build, Gate 0, Gate 1, reduced benchmark, compare.
# Exit: 0 reproduced, non-zero on the first failing step (Gate 0 / Gate 1 failures stop the run).
set -euo pipefail

bless=0; skip_data=0
for arg in "$@"; do
  case "$arg" in
    --bless) bless=1 ;;
    --skip-data) skip_data=1 ;;
    -h|--help) sed -n 2,11p "$0"; exit 0 ;;
    *) echo "unknown option: $arg" >&2; exit 2 ;;
  esac
done

cd "$(git rev-parse --show-toplevel)"
DATASET="${DATASET:-sift100k}"
QUERIES="${QUERIES:-200}"
BUILD_DIR="${BUILD_DIR:-build/release}"
commit=$(git rev-parse --short HEAD)
OUT="${REPRO_OUT:-results/repro/$(date +%F)_${commit}}"  # not OUT: final_bench.sh users often have OUT exported
REF=results/reference/repro_reference.json
mkdir -p "$OUT"

step() { printf '\n==== [%s] %s ====\n' "$(date +%T)" "$*"; }

step "1/8 environment report"
./scripts/env_report.sh > "$OUT/env.md"
git status --porcelain --untracked-files=no | grep -q . && echo "WARNING: working tree is dirty; the run is not of a clean commit"

if [[ $skip_data -eq 0 ]]; then
  step "2/8 fetch SIFT"
  ./scripts/fetch_sift.sh
  step "3/8 derived data (kmeans, attrs, ground truth)"
  # official SIFT1M ground truth only applies to the full 1M base
  official=""; [ "$DATASET" = sift1m ] && official="--check-official"
  scripts/make_derived.sh "$DATASET" --data-dir data $official
else
  echo "(skipping steps 2-3: --skip-data)"
fi

step "4/8 build (release)"
cmake --preset release
cmake --build --preset release

step "5/8 Gate 0 (C++ brute force == Python ground truth)"
"$BUILD_DIR/bench_filtered" --dataset "$DATASET" --gate0 --out "$OUT/gate0.json" | tee "$OUT/gate0.log"

step "6/8 Gate 1 (WAL replay returns identical results)"
rm -rf "$OUT/gate1db"
"$BUILD_DIR/gate1" --dataset "$DATASET" --dir "$OUT/gate1db" --queries 1000 | tee "$OUT/gate1.log"
rm -rf "$OUT/gate1db"

step "7/8 reduced final benchmark (HNSW M=16 efc=200 ef=100, $QUERIES queries)"
runs=()
# strategy:regime:t  - a small cross-section of the final sweep
for cfg in strict:indep:10 strict:indep:100 permissive:indep:100 permissive:corr:100 pre:anti:10 post:indep:500; do
  IFS=: read -r strat regime t <<<"$cfg"
  f="$OUT/bench_${strat}_${regime}_t${t}.json"
  "$BUILD_DIR/bench_filtered" --dataset "$DATASET" --strategy "$strat" --regime "$regime" --t "$t" \
    --queries "$QUERIES" --M 16 --efc 200 --ef 100 --out "$f" | tee "$OUT/bench_${strat}_${regime}_t${t}.log"
  runs+=("$f")
done

step "8/8 compare against reference"
if [[ $bless -eq 1 ]]; then
  python3 scripts/check_repro.py --bless "$REF" "${runs[@]}"
  echo "Reference written to $REF; review and commit it."
else
  python3 scripts/check_repro.py --reference "$REF" "${runs[@]}"
fi
echo "Artifacts in $OUT"
