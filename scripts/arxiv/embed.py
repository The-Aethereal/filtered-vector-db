"""Step 2: embed title + abstract and write the dataset files.

Needs sentence-transformers (OPTIONAL, not in the repo's dependencies):
    pip install sentence-transformers      # human must approve; pulls in torch
Without it this script prints a message and exits with code 2.

Reads <dir>/papers.jsonl (from select_subset.py); writes into <dir>:
  base.fvecs   N x D float32, L2-normalised (cosine == inner product)
  query.fvecs  Q x D float32, L2-normalised (held-out papers)
  attrs.ivecs  N x 4 int32: category_id, year, month, cluster_id
  query_attrs.ivecs  Q x 4 (same layout)
  ids.tsv      row id, title [category year-month, arXiv id]: what tools/paper_search displays
  vocab.tsv    attribute, name, id: lets paper_search filters use names (category=cs.LG)
  meta.tsv     row id (0-based, base rows only), arxiv_id, primary, year, month, title
  query_meta.tsv   same for queries
  categories.json  {"categories": [...], "clusters": [...]}  id -> name
cluster_id = id of the primary category's archive (cs, math, ...), the coarse "cluster".
"""
import argparse
import json
import os
import sys

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from vecs import write_fvecs, write_ivecs  # noqa: E402


def load_model_class():
    try:
        from sentence_transformers import SentenceTransformer
    except ImportError:
        print("sentence-transformers is not installed. This step is optional and needs approval:\n"
              "    pip install sentence-transformers\n"
              "Then rerun. (select_subset.py needs no extra packages; gt.py needs only numpy once the vectors exist.)", file=sys.stderr)
        raise SystemExit(2)
    return SentenceTransformer


def write_tsv(path, rows, first_id):
    with open(path, "w", encoding="utf-8") as f:
        f.write("id\tarxiv_id\tprimary\tyear\tmonth\ttitle\n")
        for i, r in enumerate(rows):
            title = r["title"].replace("\t", " ")
            f.write(f"{first_id + i}\t{r['arxiv_id']}\t{r['primary']}\t{r['year']}\t{r['month']}\t{title}\n")


def write_lookup(out_dir, base, cats, archives):
    """ids.tsv and vocab.tsv, the two text files tools/paper_search reads."""
    with open(os.path.join(out_dir, "ids.tsv"), "w", encoding="utf-8") as f:
        for i, r in enumerate(base):
            title = " ".join(r["title"].split())
            f.write(f"{i}\t{title} [{r['primary']} {r['year']}-{r['month']:02d}, arXiv:{r['arxiv_id']}]\n")
    with open(os.path.join(out_dir, "vocab.tsv"), "w", encoding="utf-8") as f:
        for attr, names in (("category", cats), ("cluster", archives)):
            for i, name in enumerate(names):
                f.write(f"{attr}\t{name}\t{i}\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dir", required=True, help="directory holding papers.jsonl")
    ap.add_argument("--model", default="sentence-transformers/all-MiniLM-L6-v2")
    ap.add_argument("--batch", type=int, default=128)
    ap.add_argument("--n-queries", type=int, default=None, help="how many trailing papers are queries (default: from selection.json)")
    a = ap.parse_args()

    st = load_model_class()  # fail early, before reading anything big
    papers = [json.loads(l) for l in open(os.path.join(a.dir, "papers.jsonl"), encoding="utf-8")]
    nq = a.n_queries
    if nq is None:
        nq = json.load(open(os.path.join(a.dir, "selection.json")))["queries"]
    base, queries = papers[:len(papers) - nq], papers[len(papers) - nq:]

    cats = sorted({p["primary"] for p in papers})
    archives = sorted({c.split(".")[0] for c in cats})
    cid = {c: i for i, c in enumerate(cats)}
    aid = {c: i for i, c in enumerate(archives)}

    def attrs(rows):
        return np.array([[cid[r["primary"]], r["year"], r["month"], aid[r["primary"].split(".")[0]]]
                         for r in rows], dtype=np.int32).reshape(-1, 4)

    model = st(a.model)

    def embed(rows):
        texts = [r["title"] + ". " + r["abstract"] for r in rows]
        v = model.encode(texts, batch_size=a.batch, show_progress_bar=True,
                         convert_to_numpy=True, normalize_embeddings=False).astype(np.float32)
        norm = np.linalg.norm(v, axis=1, keepdims=True)
        return v / np.maximum(norm, 1e-12)

    write_fvecs(os.path.join(a.dir, "base.fvecs"), embed(base))
    write_fvecs(os.path.join(a.dir, "query.fvecs"), embed(queries))
    write_ivecs(os.path.join(a.dir, "attrs.ivecs"), attrs(base))
    write_ivecs(os.path.join(a.dir, "query_attrs.ivecs"), attrs(queries))
    write_tsv(os.path.join(a.dir, "meta.tsv"), base, 0)
    write_tsv(os.path.join(a.dir, "query_meta.tsv"), queries, 0)
    write_lookup(a.dir, base, cats, archives)
    with open(os.path.join(a.dir, "categories.json"), "w") as f:
        json.dump({"model": a.model, "categories": cats, "clusters": archives}, f, indent=1)
    print(f"wrote {len(base)} base + {len(queries)} query vectors, {len(cats)} categories, {len(archives)} clusters")


if __name__ == "__main__":
    main()
