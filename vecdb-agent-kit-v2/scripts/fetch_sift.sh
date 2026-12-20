#!/usr/bin/env bash
# fetch_sift.sh - download SIFT1M (TEXMEX) into $DATA_DIR/sift and link it
# into the repo as ./data.
#
# Run this inside your WSL/Linux home directory (e.g. ~/vecdb), NOT under
# /mnt/c: that path is slow and breaks permissions and symlinks.
#
# Usage:  ./scripts/fetch_sift.sh
#         DATA_DIR=/some/dir SIFT_URL=https://mirror/sift.tar.gz ./scripts/fetch_sift.sh
# If ftp.irisa.fr is blocked on your network, set SIFT_URL to a mirror.
set -uo pipefail

DATA_DIR="${DATA_DIR:-$HOME/data}"
SIFT_URL="${SIFT_URL:-ftp://ftp.irisa.fr/local/texmex/corpus/sift.tar.gz}"
SIFT_DIR="$DATA_DIR/sift"
BASE="$SIFT_DIR/sift_base.fvecs"

mkdir -p "$SIFT_DIR" || { echo "ERROR: cannot create $SIFT_DIR" >&2; exit 1; }

if [[ -f "$BASE" ]]; then
  echo "Dataset already present in $SIFT_DIR, skipping download."
else
  tmp=$(mktemp -d "$DATA_DIR/.sift-dl.XXXX") || exit 1
  tarball="$tmp/sift.tar.gz"
  dl_ok=1
  echo "Downloading $SIFT_URL ..."
  if command -v curl >/dev/null 2>&1; then
    curl -fL --retry 3 -o "$tarball" "$SIFT_URL" || dl_ok=0
  elif command -v wget >/dev/null 2>&1; then
    wget -O "$tarball" "$SIFT_URL" || dl_ok=0
  else
    echo "ERROR: need curl or wget installed" >&2
    dl_ok=0
  fi
  # The tarball holds a sift/ folder, so extracting into DATA_DIR gives $SIFT_DIR.
  if [[ $dl_ok -eq 1 ]]; then tar -xzf "$tarball" -C "$DATA_DIR" || dl_ok=0; fi
  rm -rf "$tmp"
  if [[ $dl_ok -ne 1 ]]; then echo "ERROR: download or extract failed" >&2; exit 1; fi
fi

# Verify sizes: count * (4-byte dim + dim * 4-byte float/int) per vector.
check() {  # check <file> <expected bytes>
  local got
  got=$(stat -c %s "$SIFT_DIR/$1" 2>/dev/null || echo 0)
  if [[ "$got" -eq "$2" ]]; then
    echo "OK    $1 ($got bytes)"
    return 0
  fi
  echo "ERROR $1: expected $2 bytes, got $got" >&2
  return 1
}
status=0
check sift_base.fvecs "$((1000000 * (4 + 128 * 4)))" || status=1
check sift_query.fvecs "$((10000 * (4 + 128 * 4)))" || status=1
check sift_groundtruth.ivecs "$((10000 * (4 + 100 * 4)))" || status=1
[[ $status -eq 0 ]] || exit 1

# Link ./data in the repo root to the data directory.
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
