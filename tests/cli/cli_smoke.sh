#!/usr/bin/env bash
# End-to-end test of the vecdb and paper_search binaries (stdlib python3 writes the input files).
# Usage: cli_smoke.sh <vecdb> <paper_search>
set -euo pipefail
VECDB=$1; PAPERS=$2
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
die() { echo "FAIL: $*" >&2; exit 1; }
want() { grep -qE -- "$1" "$2" || { cat "$2" >&2; die "expected /$1/ in the output above"; }; }

# ---- vecdb: counts in stats, chosen strategy in search, metric kept ----
"$VECDB" create --dir "$T/db" --dim 2 --attrs color --metric cosine >/dev/null
for i in 1 2 3 4; do "$VECDB" insert --dir "$T/db" --id $i --vec "$i,1" --attr color=$((i % 2)) >/dev/null; done
"$VECDB" delete --dir "$T/db" --id 4 >/dev/null
"$VECDB" stats --dir "$T/db" >"$T/stats"                       # WAL only, no snapshot yet
want '^vectors  3 live, 1 deleted \(25\.0% of 4 graph nodes\)$' "$T/stats"
want '^metric   cosine$' "$T/stats"
"$VECDB" compact --dir "$T/db" >/dev/null
"$VECDB" stats --dir "$T/db" >"$T/stats"
want '^vectors  3 live, 0 deleted' "$T/stats"
"$VECDB" search --dir "$T/db" --vec 1,1 --k 2 --filter "color = 1" >"$T/hits" 2>"$T/err"
[ "$(cut -f1 "$T/hits" | tr '\n' ' ')" = "1 3 " ] || die "wrong hits: $(cat "$T/hits")"
want '^strategy=auto chosen=(pre|post|strict|permissive) ' "$T/err"

# ---- backup of a database that another process has open ----
"$VECDB" insert --dir "$T/db" --id 50 --vec 5,5 >/dev/null          # after the last checkpoint
exec 9<"$T/db/LOCK"; flock -n 9 || die "cannot take the lock"        # what an open database holds
if "$VECDB" stats --dir "$T/db" >/dev/null 2>&1; then die "the lock does not work"; fi
"$VECDB" backup --dir "$T/db" --to "$T/copy" >"$T/out" || die "backup of an open database"
want '^backed up 3 vectors, as of the last checkpoint' "$T/out"
if "$VECDB" backup --dir "$T/db" --to "$T/copy" 2>/dev/null; then die "backup over an existing directory"; fi
exec 9<&-
"$VECDB" search --dir "$T/copy" --vec 1,1 --k 2 --filter "color = 1" 2>/dev/null >"$T/hits2"
cmp "$T/hits" "$T/hits2" || die "the backup gives other results"
"$VECDB" create --dir "$T/fresh" --dim 2 >/dev/null
if "$VECDB" backup --dir "$T/fresh" --to "$T/copy2" 2>"$T/err"; then die "backup without a snapshot"; fi
want "run 'vecdb checkpoint' first" "$T/err"
[ ! -e "$T/copy2" ] || die "a failed backup left files"

# ---- help, and errors that say what to do ----
"$VECDB" --help >"$T/help" || die "--help must succeed"
want '^  vecdb search ' "$T/help"
"$VECDB" search --help >"$T/help" || die "search --help must succeed"
"$VECDB" --version | grep -q '^vecdb [0-9]' || die "--version"
for bad in "" "frobnicate" "search" "create --dir $T/x --dim 0" "create --dir $T/x --dim 4294967297"; do
  rc=0; "$VECDB" $bad >/dev/null 2>"$T/err" || rc=$?
  [ $rc = 2 ] || die "'vecdb $bad' exits $rc, want 2"
  want "vecdb --help" "$T/err"
done
rc=0; "$VECDB" search --dir "$T/db" --vec 1,1 --filtr "color = 1" >/dev/null 2>"$T/err" || rc=$?
[ $rc = 2 ] || die "a misspelled flag was ignored"
want 'search has no flag --filtr' "$T/err"
if "$VECDB" create --dir "$T/x" --dim 2 --attrs a,a 2>"$T/err"; then die "repeated name accepted"; fi
if "$VECDB" create --dir "$T/db" --dim 2 2>"$T/err"; then die "create over a database"; fi
want 'already holds a database' "$T/err"
if "$VECDB" stats --dir "$T/nothing" 2>"$T/err"; then die "stats of nothing"; fi
want 'no database in' "$T/err"
[ ! -e "$T/nothing" ] || die "a failed command created $T/nothing"

# ---- paper_search on the files scripts/arxiv/{embed,gt}.py produce ----
mkdir -p "$T/data/gt"
python3 -I - "$T/data" <<'PY'
import math, struct, sys
d = sys.argv[1]
def vecs(path, rows, fmt):
    with open(path, "wb") as f:
        for r in rows:
            f.write(struct.pack("<i%d%s" % (len(r), fmt), len(r), *r))
n = 40
angle = [i * (i + 20) / 1000 for i in range(n)]  # growing gaps: no ties
base = [(math.cos(x), math.sin(x), 0.0) for x in angle]
vecs(d + "/base.fvecs", base, "f")
vecs(d + "/query.fvecs", base[:2], "f")
vecs(d + "/attrs.ivecs", [(i % 2, 2000 + i, 1, 0) for i in range(n)], "i")
open(d + "/ids.tsv", "w").writelines(f"{i}\tPaper {i}\n" for i in range(n))
open(d + "/vocab.tsv", "w").write("category\tcs.LG\t0\ncategory\tmath.ST\t1\n")
open(d + "/gt/filters.tsv", "w").write("all\t\nodd\tcategory=math.ST year>=2011\n")
vecs(d + "/gt/all.ivecs", [(0, 1), (1, 0)], "i")
vecs(d + "/gt/odd.ivecs", [(11, 13), (11, 13)], "i")
vecs(d + "/gt/all_card.ivecs", [(n,)] * 2, "i")
vecs(d + "/gt/odd_card.ivecs", [(15,)] * 2, "i")
PY
"$PAPERS" --build --data "$T/data" --db "$T/papers" >/dev/null
echo "1 0 0" | "$PAPERS" --db "$T/papers" --data "$T/data" --k 2 --stdin-query --compare \
  --filter "category=math.ST year>=2011" >"$T/out"
want '^strategy: (pre|post|strict|permissive) \(chosen by the planner\) \| [0-9.]+ ms' "$T/out"
want '^ 1\. \[.*\] Paper 0 \(id 0\)$' "$T/out"                 # without the filter
want '^ 1\. \[.*\] Paper 11 \(id 11\)$' "$T/out"               # with it
"$PAPERS" --db "$T/papers" --data "$T/data" --k 2 --eval >"$T/eval"
want '^\| \(none\) \| 40 \| 1\.0000 ' "$T/eval"
want '^\| category=math.ST year>=2011 \| 15 \| 1\.0000 ' "$T/eval"
# the CLI opens a database that another program made
"$VECDB" stats --dir "$T/papers" >"$T/stats"
want '^metric   cosine$' "$T/stats"
want '^attrs    category,year,month,cluster$' "$T/stats"
want '^vectors  40 live' "$T/stats"
echo "cli smoke: ok"
