"""Step 3: exact ground truth (numpy only) for the unit-norm arXiv vectors.

Cosine on L2-normalised vectors = inner product, so nearest = largest dot product.
Like scripts/ground_truth.py: a float32 matmul picks k+SLACK candidates, the final top-k
uses float64 dot products and is sorted by (-score, id). Ids are base row numbers.
Filters (written to <dir>/gt/<name>.ivecs, -1 pads when fewer than k pass; a *_card.ivecs
file holds the number of passing base rows):
  all           no filter
  cat<id>       category_id == id, for the --top-cats most frequent categories
  year<Y>       year >= Y for each --years value
  cat<id>_year<Y>  top category AND year >= Y (first top category x last year)
<dir>/gt/filters.tsv lists them as name<TAB>paper_search filter, for `paper_search --eval`.
"""
import argparse
import json
import os
import sys
import time

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from vecs import read_fvecs, read_ivecs, write_ivecs  # noqa: E402

SLACK = 50


def topk_exact(queries, base, mask, k, chunk):
    """Top-k ids per query among base rows where mask is True (mask: (n,) bool)."""
    cand_ids = np.flatnonzero(mask)
    out = np.full((len(queries), k), -1, np.int32)
    if len(cand_ids) == 0:
        return out, 0
    sub = base[cand_ids]
    kk = min(k + SLACK, len(cand_ids))
    for s in range(0, len(queries), chunk):
        q = queries[s:s + chunk]
        sc = q @ sub.T
        if kk < sc.shape[1]:
            part = np.argpartition(-sc, kk - 1, axis=1)[:, :kk]
        else:
            part = np.tile(np.arange(sc.shape[1]), (len(q), 1))
        for i in range(len(q)):
            ids = cand_ids[part[i]]
            exact = base[ids].astype(np.float64) @ q[i].astype(np.float64)
            o = np.lexsort((ids, -exact))[:k]
            out[s + i, :len(o)] = ids[o]
    return out, len(cand_ids)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dir", required=True)
    ap.add_argument("--k", type=int, default=10)
    ap.add_argument("--queries", type=int, default=None, help="use only the first Q queries")
    ap.add_argument("--top-cats", type=int, default=5)
    ap.add_argument("--years", default="2000,2015,2022")
    ap.add_argument("--chunk", type=int, default=200)
    a = ap.parse_args()

    t0 = time.time()
    base = read_fvecs(os.path.join(a.dir, "base.fvecs"))
    queries = read_fvecs(os.path.join(a.dir, "query.fvecs"), a.queries)
    attrs = read_ivecs(os.path.join(a.dir, "attrs.ivecs"))
    cat, year = attrs[:, 0], attrs[:, 1]
    counts = np.bincount(cat)
    names = json.load(open(os.path.join(a.dir, "categories.json")))["categories"]
    top = [int(c) for c in np.argsort(-counts, kind="stable")[:a.top_cats]]
    years = [int(y) for y in a.years.split(",") if y]

    filters = {"all": np.ones(len(base), bool)}
    text = {"all": ""}
    for c in top:
        filters[f"cat{c}"] = cat == c
        text[f"cat{c}"] = f"category={names[c]}"
    for y in years:
        filters[f"year{y}"] = year >= y
        text[f"year{y}"] = f"year>={y}"
    if top and years:
        both = f"cat{top[0]}_year{years[-1]}"
        filters[both] = (cat == top[0]) & (year >= years[-1])
        text[both] = f"category={names[top[0]]} year>={years[-1]}"

    gt = os.path.join(a.dir, "gt")
    os.makedirs(gt, exist_ok=True)
    with open(os.path.join(gt, "filters.tsv"), "w") as f:
        f.writelines(f"{n}\t{text[n]}\n" for n in filters)
    for name, mask in filters.items():
        ids, card = topk_exact(queries, base, mask, a.k, a.chunk)
        write_ivecs(os.path.join(gt, name + ".ivecs"), ids)
        write_ivecs(os.path.join(gt, name + "_card.ivecs"), np.full((len(queries), 1), card, np.int32))
        print(f"{name}: {card} rows pass ({time.time() - t0:.1f}s)")


if __name__ == "__main__":
    main()
