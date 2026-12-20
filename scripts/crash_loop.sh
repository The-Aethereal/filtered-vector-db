#!/usr/bin/env bash
# Day 10 B "Done when": 500 kill -9 runs at dim 16 + 20 runs at dim 128, 0 violations.
#   scripts/crash_loop.sh [path/to/crash_harness] [work-dir] [seed]
# Use a work dir on local disk (not a network mount).
set -euo pipefail
BIN="${1:-build/release/crash_harness}"
DIR="${2:-/tmp/crash_loop.$$}"
SEED="${3:-1}"
[ -x "$BIN" ] || { echo "crash_loop: $BIN not found; build target crash_harness" >&2; exit 2; }
mkdir -p "$DIR"
rc=0
"$BIN" --runs 500 --dim 16 --seed "$SEED" --dir "$DIR/d16" --max-ms 2000 --min-ms 50 || rc=1
"$BIN" --runs 20 --dim 128 --seed "$((SEED + 1))" --dir "$DIR/d128" --max-ms 2000 --min-ms 50 || rc=1
if [ "$rc" -eq 0 ]; then echo "crash_loop: PASS"; rm -rf "$DIR"; else echo "crash_loop: FAIL (dirs kept in $DIR)"; fi
exit "$rc"
