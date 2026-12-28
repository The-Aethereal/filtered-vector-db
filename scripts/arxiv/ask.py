#!/usr/bin/env python3
"""Search papers by text with the paper_search binary.

  python3 scripts/arxiv/ask.py "graph neural networks for molecules" \
      --filter "category=cs.LG year>=2020" --db /tmp/papersdb --data data/arxiv \
      [--bin build/release/paper_search] [--model all-MiniLM-L6-v2] [--k 10] [--no-compare]

  python3 scripts/arxiv/ask.py --db ... --data ...        # no question: asks for one after the other

Starting is slow (PyTorch, the model, the database), a question is not. With no question on the command line,
everything is loaded once and each further question takes milliseconds. A line may end in " | filters".
sentence-transformers is optional: without it, the script exits with a hint (use paper_search's
--query-fvecs mode instead). The model must be the one used to embed the corpus. The website (web/) does the same
without PyTorch.
"""
import argparse
import subprocess
import sys
import time


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("query", nargs="?")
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
    model = SentenceTransformer(a.model)

    def floats(text):
        vec = model.encode([text], normalize_embeddings=True, show_progress_bar=False)[0]
        return " ".join(f"{x:.8g}" for x in vec.tolist())

    cmd = [a.bin, "--db", a.db, "--data", a.data, "--k", str(a.k), "--strategy", a.strategy]
    if a.query is not None:
        cmd += ["--stdin-query", "--filter", a.filter] + ([] if a.no_compare else ["--compare"])
        sys.exit(subprocess.run(cmd, input=floats(a.query), text=True).returncode)

    # One paper_search process for all questions: its "v [filters]" command reads a vector from the next line.
    search = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    def answer():
        out = ""
        while not out.endswith("\n> "):
            c = search.stdout.read(1)
            if not c:
                sys.exit("paper_search stopped")
            out += c
        return out[:-2]

    answer()
    while True:
        try:
            line = input("question [| filters]: ").strip()
        except (EOFError, KeyboardInterrupt):
            print()
            break
        if not line:
            continue
        text, _, where = line.partition("|")
        t0 = time.perf_counter()
        search.stdin.write(f"v {where.strip() or a.filter}\n{floats(text.strip())}\n")
        search.stdin.flush()
        print(answer() + f"({(time.perf_counter() - t0) * 1000:.0f} ms in all)")
    search.communicate("quit\n")


if __name__ == "__main__":
    main()
