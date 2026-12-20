#!/usr/bin/env bash
# fetch_gist.sh - download GIST1M (TEXMEX, 960-d) into $DATA_DIR/gist.
# Same layout/behaviour as fetch_sift.sh. Idempotent: skips if already present.
#
# The tarball is ~2.6 GB compressed, ~5.6 GB extracted (base 3.8 GB, learn 1.9 GB):
# check free disk space first. gist100k only reads the first 100k base vectors.
#
# Usage:  ./scripts/fetch_gist.sh
#         DATA_DIR=/some/dir GIST_URL=https://mirror/gist.tar.gz ./scripts/fetch_gist.sh
set -uo pipefail

DATA_DIR="${DATA_DIR:-$HOME/data}"
GIST_URL="${GIST_URL:-ftp://ftp.irisa.fr/local/texmex/corpus/gist.tar.gz}"
GIST_DIR="$DATA_DIR/gist"
BASE="$GIST_DIR/gist_base.fvecs"

mkdir -p "$GIST_DIR" || { echo "ERROR: cannot create $GIST_DIR" >&2; exit 1; }

if [[ -f "$BASE" ]]; then
  echo "Dataset already present in $GIST_DIR, skipping download."
else
  tmp=$(mktemp -d "$DATA_DIR/.gist-dl.XXXX") || exit 1
  tarball="$tmp/gist.tar.gz"
  dl_ok=1
  echo "Downloading $GIST_URL ..."
  if command -v curl >/dev/null 2>&1; then
    curl -fL --retry 3 -C - -o "$tarball" "$GIST_URL" || dl_ok=0
  elif command -v wget >/dev/null 2>&1; then
    wget -c -O "$tarball" "$GIST_URL" || dl_ok=0
  else
    echo "ERROR: need curl or wget installed" >&2
    dl_ok=0
  fi
  # The tarball holds a gist/ folder, so extracting into DATA_DIR gives $GIST_DIR.
  if [[ $dl_ok -eq 1 ]]; then tar -xzf "$tarball" -C "$DATA_DIR" || dl_ok=0; fi
  rm -rf "$tmp"
  if [[ $dl_ok -ne 1 ]]; then echo "ERROR: download or extract failed" >&2; exit 1; fi
fi

# Verify sizes: count * (4-byte dim + dim * 4-byte float/int) per vector.
check() {  # check <file> <expected bytes>
  local got
  got=$(stat -c %s "$GIST_DIR/$1" 2>/dev/null || echo 0)
  if [[ "$got" -eq "$2" ]]; then
    echo "OK    $1 ($got bytes)"
    return 0
  fi
  echo "ERROR $1: expected $2 bytes, got $got" >&2
  return 1
}
status=0
check gist_base.fvecs "$((1000000 * (4 + 960 * 4)))" || status=1
check gist_query.fvecs "$((1000 * (4 + 960 * 4)))" || status=1
check gist_groundtruth.ivecs "$((1000 * (4 + 100 * 4)))" || status=1
[[ $status -eq 0 ]] || exit 1

# Link ./data in the repo root to the data directory (same as fetch_sift.sh).
repo=$(git rev-parse --show-toplevel 2>/dev/null) || {
  echo "ERROR: not inside a git repo; no data link created" >&2
  exit 1
}
if [[ -e "$repo/data" || -L "$repo/data" ]]; then
  echo "$repo/data already exists, leaving it alone."
else
  ln -s "$DATA_DIR" "$repo/data" && echo "Linked $repo/data -> $DATA_DIR"
fi
exit 0
