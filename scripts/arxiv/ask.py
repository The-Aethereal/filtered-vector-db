#!/usr/bin/env python3
"""Embed a text query and run it through the paper_search binary (filtered vs unfiltered).

  python3 scripts/arxiv/ask.py "graph neural networks for molecules" \
      --filter "category=cs.LG year>=2020" --db /tmp/papersdb --data data/arxiv \
      [--bin build/release/paper_search] [--model all-MiniLM-L6-v2] [--k 10] [--no-compare]

sentence-transformers is optional: without it, the script exits with a hint (use paper_search's
--query-fvecs mode instead). The model must be the one used to embed the corpus.
"""
import argparse
import subprocess
import sys


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("query")
    ap.add_argument("--filter", default="")
    ap.add_argument("--db", required=True)
    ap.add_argument("--data", required=True)
    ap.add_argument("--bin", default="build/release/paper_search")
    ap.add_argument("--model", default="all-MiniLM-L6-v2")
    ap.add_argument("--k", type=int, default=10)
    ap.add_argument("--strategy", default="auto")
    ap.add_argument("--no-compare", action="store_true")
    a = ap.parse_args()
    try:
        from sentence_transformers import SentenceTransformer
    except ImportError:
        sys.exit("sentence-transformers is not installed (optional). Install it, or run paper_search "
                 "with --query-fvecs and the REPL command 'q N [filters]'.")
    vec = SentenceTransformer(a.model).encode([a.query], normalize_embeddings=True)[0]
    cmd = [a.bin, "--db", a.db, "--data", a.data, "--stdin-query", "--k", str(a.k),
           "--strategy", a.strategy, "--filter", a.filter]
    if not a.no_compare:
        cmd.append("--compare")
    payload = " ".join(f"{x:.8g}" for x in vec.tolist())
    sys.exit(subprocess.run(cmd, input=payload, text=True).returncode)


if __name__ == "__main__":
    main()
