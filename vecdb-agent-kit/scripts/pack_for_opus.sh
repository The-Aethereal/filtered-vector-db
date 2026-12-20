#!/usr/bin/env bash
# Pack a small, focused context file for Claude Opus (review or debugging).
# Usage:
#   ./scripts/pack_for_opus.sh                         # daily review: diff since the latest review/* tag
#   ./scripts/pack_for_opus.sh -b <ref>                # diff since <ref> (commit, tag, HEAD~3, ...)
#   ./scripts/pack_for_opus.sh -n handoff.md a.cc b.h  # stuck: include a note file + specific source files
# Output: opus_pack.md (gitignored). Upload that one file.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
BASE=""; NOTE=""; OUT=opus_pack.md
while getopts "b:n:o:" o; do case $o in b) BASE=$OPTARG;; n) NOTE=$OPTARG;; o) OUT=$OPTARG;; *) exit 2;; esac; done
shift $((OPTIND-1))
if [[ -z "$BASE" ]]; then
  BASE=$(git tag --list 'review/*' --sort=-creatordate | head -n1)
  [[ -z "$BASE" ]] && BASE=$(git rev-list --max-parents=0 HEAD | tail -n1)
fi
EXCL=(':(exclude)third_party' ':(exclude)docs/roadmap' ':(exclude)results' ':(exclude)*.json' ':(exclude)*.ivecs' ':(exclude)*.fvecs')
{
  echo "# vecdb context pack — $(date +%F) — $(git rev-parse --short HEAD) on $(git branch --show-current)"
  echo; echo "Diff base: \`$BASE\`"
  [[ -n "$NOTE" ]] && { echo; echo "## Note / handoff"; cat "$NOTE"; }
  for s in docs/status/A.md docs/status/B.md; do [[ -f $s ]] && { echo; echo "## $s"; cat "$s"; }; done
  echo; echo "## Commits since base"; echo '```'; git log --oneline "$BASE"..HEAD; echo '```'
  echo; echo "## Diffstat"; echo '```'; git diff --stat "$BASE" -- . "${EXCL[@]}"; echo '```'
  if [[ $# -eq 0 ]]; then
    echo; echo "## Diff (excluding third_party, roadmap, data, results)"; echo '```diff'
    git diff "$BASE" -- . "${EXCL[@]}"; echo '```'
  fi
  for f in "$@"; do echo; echo "## File: $f"; echo '```cpp'; cat -n "$f"; echo '```'; done
  for l in build-logs/*-test.log; do [[ -f $l ]] && { echo; echo "## Last test output: $l (tail)"; echo '```'; tail -n 30 "$l"; echo '```'; }; done
} > "$OUT"
chars=$(wc -c < "$OUT")
echo "Wrote $OUT: ~$((chars/4)) tokens."
(( chars > 200000 )) && echo "! Big pack (>50k tokens). Use -b with a closer base, or pass only the relevant files." || true
