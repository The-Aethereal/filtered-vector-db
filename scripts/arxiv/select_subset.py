"""Step 1: pick a subset of the arXiv metadata snapshot (stdlib only).

Input : arxiv-metadata-oai-snapshot.json (JSON Lines, downloaded by hand, see docs/arxiv_dataset.md)
Output: <out>/papers.jsonl  one line per selected paper: base papers first, then held-out queries
        <out>/selection.json  counts and parameters
Selection is deterministic: papers that pass the filters are reservoir-sampled with --seed.
"""
import argparse
import json
import os
import random
import re

# A paper is kept only if its update/publication year is known and it has text.


def primary(cats):
    return cats.split()[0] if cats and cats.strip() else ""


def parse_year_month(rec):
    """(year, month) of the first version, else of the arXiv id; None if neither parses."""
    versions = rec.get("versions") or []
    if versions:
        m = re.match(r"\w{3}, \d+ (\w{3}) (\d{4})", versions[0].get("created", ""))
        if m:
            months = "Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec".split()
            if m.group(1) in months:
                return int(m.group(2)), months.index(m.group(1)) + 1
    m = re.search(r"(\d{2})(\d{2})\.\d{4,5}$", rec.get("id", ""))  # new-style id YYMM.NNNNN
    if m and 1 <= int(m.group(2)) <= 12:
        return 2000 + int(m.group(1)), int(m.group(2))
    return None


def clean(s):
    return " ".join((s or "").split())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--input", required=True, help="arxiv-metadata-oai-snapshot.json")
    ap.add_argument("--out", required=True, help="output directory")
    ap.add_argument("--n", type=int, default=100_000, help="base papers")
    ap.add_argument("--queries", type=int, default=1000, help="held-out query papers")
    ap.add_argument("--archives", default="", help="comma list of archive prefixes to keep, e.g. cs,math,stat,physics; empty = all")
    ap.add_argument("--min-year", type=int, default=1991)
    ap.add_argument("--min-abstract-chars", type=int, default=200)
    ap.add_argument("--seed", type=int, default=42)
    a = ap.parse_args()

    keep = {x for x in a.archives.split(",") if x}
    rng = random.Random(a.seed)
    want = a.n + a.queries
    pool = []  # reservoir
    seen = 0
    with open(a.input, "r", encoding="utf-8") as f:
        for line in f:
            try:
                r = json.loads(line)
            except ValueError:
                continue
            cats = r.get("categories", "")
            p = primary(cats)
            if not p or (keep and p.split(".")[0] not in keep):
                continue
            ym = parse_year_month(r)
            title, abstract = clean(r.get("title")), clean(r.get("abstract"))
            if ym is None or ym[0] < a.min_year or not title or len(abstract) < a.min_abstract_chars:
                continue
            item = {"arxiv_id": r["id"], "title": title, "abstract": abstract,
                    "primary": p, "year": ym[0], "month": ym[1]}
            seen += 1
            if len(pool) < want:
                pool.append(item)
            else:
                j = rng.randrange(seen)
                if j < want:
                    pool[j] = item
    if len(pool) < want:
        print(f"warning: only {len(pool)} papers pass the filters (wanted {want}); "
              f"using {max(0, len(pool) - a.queries)} base papers")
    rng.shuffle(pool)
    nq = min(a.queries, len(pool) // 10)  # never hold out more than 10% when the pool is small
    ordered = pool[nq:] + pool[:nq]  # base first, queries last
    os.makedirs(a.out, exist_ok=True)
    with open(os.path.join(a.out, "papers.jsonl"), "w", encoding="utf-8") as f:
        for it in ordered:
            f.write(json.dumps(it, ensure_ascii=False) + "\n")
    with open(os.path.join(a.out, "selection.json"), "w") as f:
        json.dump({"base": len(pool) - nq, "queries": nq, "eligible_seen": seen,
                   "archives": sorted(keep), "min_year": a.min_year, "seed": a.seed}, f, indent=1)
    print(f"eligible {seen}; wrote {len(pool) - nq} base + {nq} query papers to {a.out}/papers.jsonl")


if __name__ == "__main__":
    main()
