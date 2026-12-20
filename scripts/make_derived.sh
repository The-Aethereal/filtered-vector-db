#!/usr/bin/env bash
# One-shot derived-data pipeline: kmeans -> attrs -> ground truth, with timing.
# Usage: scripts/make_derived.sh <dataset> [--data-dir DIR] [--queries N] [--force] [--check-official]
# Resumable: finished steps are skipped, interrupted ones continue. See scripts/README_data.md.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
[ $# -ge 1 ] || { sed -n '2,4p' "${BASH_SOURCE[0]}"; exit 2; }
ds="$1"; shift
common=(--dataset "$ds")
km=(); gt=()
while [ $# -gt 0 ]; do
  case "$1" in
    --data-dir) common+=(--data-dir "$2"); shift 2 ;;
    --queries)  km+=(--queries "$2"); gt+=(--queries "$2"); shift 2 ;;
    --force)    km+=(--force); gt+=(--force); shift ;;
    --check-official) gt+=(--check-official); shift ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
done
step() {
  local name="$1"; shift
  local t0=$SECONDS
  echo "=== $name ==="
  python3 "$here/$name" "$@"
  echo "=== $name: $((SECONDS - t0))s ==="
}
total=$SECONDS
step kmeans.py "${common[@]}" ${km[@]+"${km[@]}"}
step gen_attrs.py "${common[@]}"
step ground_truth.py "${common[@]}" ${gt[@]+"${gt[@]}"}
echo "make_derived $ds: all steps done in $((SECONDS - total))s"
