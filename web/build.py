"""Builds the site's data: a vecdb directory with one vector per paper, and an SQLite file with the texts.

    python -m web.build --out web/var/sample                       # the bundled sample
    python -m web.build --out web/var/full --source DIR            # a directory from scripts/arxiv/
"""
import argparse
import gzip
import json
import os
import re
import shutil
import sqlite3
import struct
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "python"))
import vecdb  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
ATTRS = ["category", "year", "month"]
DIM = 384

_ACCENTS = re.compile(r"\\[\"'`^~=.uvHckbdrt]\s*\{?\\?([a-zA-Z])\}?")
_COMMAND = re.compile(r"\\(?:mathbb|mathbf|mathcal|mathrm|mathsf|mathfrak|text|textit|textbf|emph|operatorname|bm|boldsymbol)\s*\{([^{}]*)\}")
_SYMBOLS = {"alpha": "α", "beta": "β", "gamma": "γ", "delta": "δ", "epsilon": "ε", "varepsilon": "ε",
            "lambda": "λ", "mu": "μ", "pi": "π", "sigma": "σ", "tau": "τ", "phi": "φ", "varphi": "φ", "chi": "χ",
            "psi": "ψ", "omega": "ω", "theta": "θ", "kappa": "κ", "rho": "ρ", "eta": "η", "zeta": "ζ", "xi": "ξ",
            "nu": "ν", "ell": "ℓ", "infty": "∞", "times": "×", "to": "→", "rightarrow": "→", "leq": "≤", "le": "≤",
            "geq": "≥", "ge": "≥", "sim": "~", "approx": "≈", "pm": "±", "cdot": "·", "in": "∈", "Gamma": "Γ",
            "Delta": "Δ", "Lambda": "Λ", "Sigma": "Σ", "Omega": "Ω", "Phi": "Φ", "Psi": "Ψ", "neq": "≠",
            "ldots": "…", "dots": "…", "cdots": "…", "circ": "°", "partial": "∂", "nabla": "∇", "sqrt": "√",
            "sum": "∑", "int": "∫", "log": "log", "min": "min", "max": "max", "exp": "exp", "%": "%"}


def plain(text):
    """LaTeX in arXiv titles and abstracts, reduced to something a person can read."""
    text = _ACCENTS.sub(r"\1", text)
    for _ in range(3):
        text = _COMMAND.sub(r"\1", text)
    text = re.sub(r"\\([a-zA-Z]+|%)", lambda m: _SYMBOLS.get(m.group(1), " "), text)
    text = text.replace("\\&", "&").replace("\\_", "_").replace("$", "").replace("~", " ")
    text = re.sub(r"[{}\\]", "", text)
    return " ".join(text.split())


def read_sample():
    """Yields (paper, vector bytes) from web/sample/."""
    with gzip.open(os.path.join(HERE, "sample", "vectors.i8.gz")) as f:
        raw = f.read()
    with gzip.open(os.path.join(HERE, "sample", "papers.jsonl.gz"), "rt", encoding="utf-8") as f:
        for i, line in enumerate(f):
            yield json.loads(line), struct.unpack("%db" % DIM, raw[i * DIM:(i + 1) * DIM])


def read_source(path):
    """Yields (paper, vector) from papers.jsonl and base.fvecs (scripts/arxiv/embed.py)."""
    record = struct.Struct("<i%df" % DIM)
    with open(os.path.join(path, "base.fvecs"), "rb") as v, \
            open(os.path.join(path, "papers.jsonl"), encoding="utf-8") as p:
        while True:
            b = v.read(record.size)
            if not b:
                return
            dim, *values = record.unpack(b)
            if dim != DIM:
                raise SystemExit("base.fvecs has dimension %d, the site needs %d" % (dim, DIM))
            yield json.loads(p.readline()), values


def build(rows, out):
    """Builds into out + '.tmp' and renames at the end, so `out` is always complete."""
    tmp = out + ".tmp"
    shutil.rmtree(tmp, ignore_errors=True)
    os.makedirs(tmp)
    t0 = time.time()
    categories = {}
    texts = sqlite3.connect(os.path.join(tmp, "papers.sqlite"))
    texts.executescript("""
        CREATE TABLE papers(id INTEGER PRIMARY KEY, arxiv_id TEXT, title TEXT, abstract TEXT, category INTEGER,
                            year INTEGER, month INTEGER);
        CREATE INDEX by_arxiv_id ON papers(arxiv_id);
        CREATE INDEX by_category ON papers(category);
        CREATE TABLE categories(id INTEGER PRIMARY KEY, code TEXT);
        CREATE VIRTUAL TABLE words USING fts5(title, abstract, content='papers', content_rowid='id',
                                              tokenize='porter unicode61');""")
    n = 0
    with vecdb.VecDB(os.path.join(tmp, "db"), DIM, ATTRS, metric="cosine", sync="none",
                     checkpoint_every=0) as db:  # one checkpoint at the end is enough
        for i, (p, vector) in enumerate(rows):
            c = categories.setdefault(p["primary"], len(categories))
            db.insert(i, vector, {"category": c, "year": p["year"], "month": p["month"]})
            texts.execute("INSERT INTO papers VALUES(?,?,?,?,?,?,?)",
                          (i, p["arxiv_id"], plain(p["title"]), plain(p["abstract"]), c, p["year"], p["month"]))
            n = i + 1
            if n % 20000 == 0:
                print("  %d papers, %.0f s" % (n, time.time() - t0), flush=True)
        db.checkpoint()
    texts.executemany("INSERT INTO categories VALUES(?,?)", [(i, c) for c, i in categories.items()])
    texts.execute("INSERT INTO words(words) VALUES('rebuild')")
    texts.commit()
    texts.execute("INSERT INTO words(words) VALUES('optimize')")
    texts.commit()
    texts.close()
    if os.path.exists(out):
        shutil.rmtree(out)
    os.rename(tmp, out)
    print("built %d papers into %s in %.1f s" % (n, out, time.time() - t0), flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True)
    ap.add_argument("--source", help="directory with papers.jsonl and base.fvecs; default: the bundled sample")
    ap.add_argument("--if-missing", action="store_true", help="do nothing if --out already exists")
    a = ap.parse_args()
    if a.if_missing and os.path.exists(a.out):
        return
    build(read_source(a.source) if a.source else read_sample(), a.out)


if __name__ == "__main__":
    main()
