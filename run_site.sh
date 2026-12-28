#!/usr/bin/env bash
# Starts the paper search site from a fresh clone:  ./run_site.sh [--no-model] [--port 8000] [--host 127.0.0.1]
# The first run builds the engine and the bundled sample (about 10,000 papers) and downloads about 100 MB of Python
# packages and a 23 MB language model. Without the model (--no-model, or no network) texts are matched by words.
set -euo pipefail
cd "$(dirname "$0")"
MODEL=1 PORT=${PORT:-8000} HOST=127.0.0.1
while [ $# -gt 0 ]; do
  case $1 in
    --no-model) MODEL=0; shift ;;
    --port) PORT=${2:?--port needs a number}; shift 2 ;;
    --host) HOST=${2:?--host needs an address}; shift 2 ;;
    *) sed -n '2,4s/^# //p' "$0"; exit 2 ;;
  esac
done
need() { command -v "$1" >/dev/null || { echo "run_site.sh needs $1. On Ubuntu: sudo apt install build-essential cmake ninja-build git python3-venv" >&2; exit 1; }; }
PY=web/var/venv/bin/python
if [ -z "${VECDB_LIB:-}" ]; then
  need cmake; need ninja; need git; need python3
  echo "building the engine (a minute or two the first time) ..."
  cmake --preset release -DVECDB_BUILD_TESTS=OFF -DVECDB_BUILD_BENCH=OFF >web-build.log 2>&1 \
    && cmake --build --preset release --target vecdb_c >>web-build.log 2>&1 \
    || { tail -20 web-build.log >&2; echo "the build failed; the full log is web-build.log" >&2; exit 1; }
  rm -f web-build.log
  export VECDB_LIB=$PWD/build/release/libvecdb_c.so
fi
mkdir -p web/var
if ! cmp -s web/requirements.txt web/var/venv/installed.txt; then
  echo "installing Python packages into web/var/venv ..."
  python3 -m venv web/var/venv || { echo "Python's venv module is missing. On Ubuntu: sudo apt install python3-venv" >&2; exit 1; }
  $PY -m pip install -q --disable-pip-version-check -r web/requirements.txt
  cp web/requirements.txt web/var/venv/installed.txt
fi
$PY -m web.build --if-missing --out web/var/sample
if [ $MODEL = 1 ]; then
  $PY -m web.embed || echo "no language model: free text will be matched by words" >&2
fi
echo; echo "Open http://localhost:$PORT  (stop with Ctrl+C)"; echo
exec $PY -m web.app --host "$HOST" --port "$PORT"
