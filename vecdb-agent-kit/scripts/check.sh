#!/usr/bin/env bash
# Verification loop: configure + build + test, printing only what matters.
# Usage: ./scripts/check.sh [preset]   (default: debug; also: asan, tsan, release)
# Exit code 0 = all green. Full logs: build-logs/<preset>-{configure,build,test}.log
set -uo pipefail
PRESET="${1:-debug}"
cd "$(git rev-parse --show-toplevel 2>/dev/null || pwd)"
LOG=build-logs; mkdir -p "$LOG"

if [[ ! -f CMakeLists.txt ]]; then
  echo "check: no CMakeLists.txt yet — nothing to build (OK before Day 1 A)."; exit 0
fi

fail() { # $1 = step, $2 = log file
  echo "✗ $1 FAILED ($PRESET). First errors:"
  grep -nE "error|Error|FAILED|undefined reference|AddressSanitizer|runtime error|ThreadSanitizer" "$2" | head -n 25
  echo "--- last lines ---"; tail -n 15 "$2"
  echo "(full log: $2)"; exit 1
}

cmake --preset "$PRESET" >"$LOG/$PRESET-configure.log" 2>&1 || fail configure "$LOG/$PRESET-configure.log"
cmake --build --preset "$PRESET" -j "$(nproc)" >"$LOG/$PRESET-build.log" 2>&1 || fail build "$LOG/$PRESET-build.log"
ctest --preset "$PRESET" --output-on-failure >"$LOG/$PRESET-test.log" 2>&1 || fail test "$LOG/$PRESET-test.log"

# Formatting: only files changed vs HEAD, only if clang-format exists. Warn, don't fail.
if command -v clang-format >/dev/null && [[ -f .clang-format ]]; then
  changed=$(git diff --name-only HEAD -- '*.cc' '*.h' '*.cpp' '*.hpp' 2>/dev/null | grep -v '^third_party/' || true)
  [[ -n "$changed" ]] && ! clang-format --dry-run --Werror $changed >/dev/null 2>&1 \
    && echo "! formatting: run  clang-format -i $changed"
fi

echo "✓ check passed ($PRESET): $(grep -E 'tests passed' "$LOG/$PRESET-test.log" | tail -n1)"
