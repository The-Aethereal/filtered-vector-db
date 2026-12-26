#!/usr/bin/env bash
# The default command of the Docker image: the main features on 20,000 generated vectors.
set -euo pipefail
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
say() { printf '\n\033[1m# %s\033[0m\n' "$*"; }
run() { printf '$ %s\n' "$*" | sed "s|$T|/tmp/demo|g"; "$@" 2>&1 | sed "s|$T|/tmp/demo|g"; }

python3 - "$T" <<'PY'
import random, struct, sys
r = random.Random(1); n, dim = 20000, 32
with open(sys.argv[1] + "/base.fvecs", "wb") as f, open(sys.argv[1] + "/attrs.ivecs", "wb") as a:
    for i in range(n):
        f.write(struct.pack("<i%df" % dim, dim, *[r.gauss(0, 1) for _ in range(dim)]))
        a.write(struct.pack("<iii", 2, r.randrange(1000), 2000 + r.randrange(25)))
PY
say "Load 20,000 vectors (32-d) with two attributes: category (0-999) and year (2000-2024)"
run vecdb load-fvecs --dir "$T/db" --file "$T/base.fvecs" --attrs "$T/attrs.ivecs" --attr-names category,year
run vecdb stats --dir "$T/db" | sed '/^files/,$d'
say "Few vectors pass the filter: the planner scans just those (chosen=pre)"
run vecdb search --dir "$T/db" --query-file "$T/base.fvecs" --row 7 --k 3 --filter "category = 5"
say "Most pass: it walks the graph and drops the rest (chosen=post)"
run vecdb search --dir "$T/db" --query-file "$T/base.fvecs" --row 7 --k 3 --filter "year BETWEEN 2005 AND 2024"
say "The same from Python"
cat <<'PY' | tee "$T/demo.py"
import vecdb
with vecdb.VecDB("/tmp/pydb", dim=3, attrs=["year"], metric="cosine") as db:
    db.insert(1, [1, 0, 0], {"year": 2019})
    db.insert(2, [1, 1, 0], {"year": 2023})
    print(db.search([1, 0.1, 0], k=5, filter="year BETWEEN 2020 AND 2024"))
PY
python3 "$T/demo.py"
say "kill -9 the writer 5 times at random moments; every acknowledged write must survive"
run crash_harness --runs 5 --dim 16 --seed 1 --dir "$T/crash" --min-ms 50 --max-ms 800 | tail -1
