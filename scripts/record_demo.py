#!/usr/bin/env python3
"""Record the terminal demo (docs/demo.gif, docs/demo.mp4): runs every command for real in a pty.

  python3 scripts/record_demo.py --data data/arxiv/d100k --papers-db /tmp/papersdb --out /tmp/demo.cast
  agg --idle-time-limit 60 --font-size 16 --theme github-dark /tmp/demo.cast docs/demo.gif

Captions are shell comments; output is what the commands print, unedited. Waits for a command longer
than MAX_WAIT seconds are shortened to it (the screen says so); latencies in the output are real. Needs a release build, SIFT1M in data/sift with
scripts/make_derived.sh sift100k done, and the arXiv database (docs/arxiv_dataset.md). Stdlib only.
Writes asciicast v2 (https://docs.asciinema.org/manual/asciicast/v2/).
"""
import argparse
import codecs
import json
import os
import pty
import select
import shutil
import struct
import subprocess
import sys
import tempfile
import termios
import time
from fcntl import ioctl

COLS, ROWS = 146, 30
MAX_WAIT = 1.5
GREEN, CYAN, BOLD, RESET = "\x1b[32m", "\x1b[38;2;121;192;255m", "\x1b[1m", "\x1b[0m"


class Cast:
    def __init__(self, path):
        self.f = open(path, "w", encoding="utf-8")
        head = {"version": 2, "width": COLS, "height": ROWS, "title": "filtered-vector-db",
                "env": {"TERM": "xterm-256color", "SHELL": "/bin/bash"}}
        self.f.write(json.dumps(head) + "\n")
        self.t0 = time.monotonic()
        self.shift = 0.0  # added pauses: recorded, not slept

    def out(self, text):
        self.f.write(json.dumps([round(time.monotonic() - self.t0 + self.shift, 4), "o", text]) + "\n")

    def pause(self, s):
        self.shift += s

    def caption(self, text):
        self.out(f"{CYAN}# {text}{RESET}\r\n")
        self.pause(1.2)

    def type(self, cmd):
        self.out(f"{GREEN}${RESET} {BOLD}")
        for ch in cmd:
            self.out(ch.replace("\n", "\r\n"))
            self.pause(0.022)
        self.out(f"{RESET}\r\n")
        self.pause(0.3)

    def run(self, cmd, env, shown=None, hold=2.0):
        """Type `shown` (default: cmd), run cmd in a pty, record its output. A failure aborts."""
        self.type(shown or cmd)
        master, slave = pty.openpty()
        ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", ROWS, COLS, 0, 0))
        p = subprocess.Popen(["bash", "-o", "pipefail", "-c", cmd], stdin=subprocess.DEVNULL, stdout=slave,
                             stderr=slave, env=env, close_fds=True)
        os.close(slave)
        last = time.monotonic()
        dec = codecs.getincrementaldecoder("utf-8")("replace")
        while True:
            if select.select([master], [], [], 0.1)[0]:
                try:
                    b = os.read(master, 65536)
                except OSError:  # EIO: the child closed the pty
                    break
                if not b:
                    break
                now = time.monotonic()
                self.shift -= max(0.0, now - last - MAX_WAIT)
                last = now
                self.out(dec.decode(b))
            elif p.poll() is not None:
                break
        os.close(master)
        if p.wait() != 0:
            sys.exit(f"demo command failed ({p.returncode}): {cmd}")
        self.shift -= max(0.0, time.monotonic() - last - MAX_WAIT)
        self.out("\r\n")
        self.pause(hold)

    def clear(self):
        self.out("\x1b[2J\x1b[H")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", required=True, help="arXiv dataset directory")
    ap.add_argument("--papers-db", required=True)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    tmp = tempfile.mkdtemp(prefix="vecdb-demo-")
    env = dict(os.environ, PATH=os.path.abspath("build/release") + ":" + os.environ["PATH"], DB=tmp + "/db",
               TMPDIR=tmp, PAPERS=os.path.abspath(a.papers_db), ARXIV=os.path.abspath(a.data),
               HF_HUB_OFFLINE="1", TOKENIZERS_PARALLELISM="false", TERM="xterm-256color")
    c = Cast(a.out)
    try:
        c.caption("filtered-vector-db: a filtered vector database in C++20, built from scratch")
        c.caption("HNSW graph + Roaring-bitmap filters + write-ahead log. No FAISS, no hnswlib.")
        c.caption("Every command below runs for real; only waiting time is shortened.")
        c.out("\r\n")
        c.caption("1. Load 100,000 SIFT vectors (128-d) with 4 attributes each")
        c.run("vecdb load-fvecs --dir $DB --file data/sift/sift_base.fvecs --limit 100000 "
              "--attrs data/derived/sift100k/attrs.ivecs --attr-names sel,category,day,cluster",
              env, "vecdb load-fvecs --dir $DB --file data/sift/sift_base.fvecs --limit 100000 \\\n"
              "    --attrs data/derived/sift100k/attrs.ivecs --attr-names sel,category,day,cluster")
        c.run("vecdb stats --dir $DB | head -7", env, hold=2.5)
        c.clear()
        c.caption("2. Filtered search. The planner picks a strategy per query from the filter's selectivity")
        q = "vecdb search --dir $DB --query-file data/sift/sift_query.fvecs --k 3"
        c.caption("0.1 % of the vectors pass: scan just those ('pre')")
        c.run(q + ' --filter "sel = 0"', env)
        c.caption("half of them pass: walk the graph, then drop what fails ('post')")
        c.run(q + ' --filter "sel BETWEEN 0 AND 499"', env, hold=3)
        c.clear()
        c.caption("3. Durability: kill -9 the writer at a random moment, reopen, check every acknowledged write")
        c.run("crash_harness --runs 10 --dim 16 --seed 1 --dir $TMPDIR/crash --min-ms 50 --max-ms 1000 | tail -4",
              env, hold=3)
        c.clear()
        c.caption("4. Real data: 100,000 arXiv papers, embedded with all-MiniLM-L6-v2 (384-d)")
        c.caption("the same question without a filter, then only cs.LG papers from 2020 on")
        ask = 'scripts/arxiv/ask.py "graph neural networks for molecules" --k 5 --db $PAPERS --data $ARXIV'
        c.run(f'"{sys.executable}" ' + ask + ' --filter "category=cs.LG year>=2020" 2>/dev/null', env,
              "python3 " + ask + ' \\\n    --filter "category=cs.LG year>=2020" 2>/dev/null', hold=7)
        c.clear()
        c.caption("5. How good is it? 1,000 held-out papers as queries, against exact search")
        c.run("paper_search --db $PAPERS --data $ARXIV --eval | grep -v -- --- | column -t -s'|'", env, hold=6)
        c.caption("Benchmarks, design notes and durability tests: github.com/The-Aethereal/filtered-vector-db")
        c.pause(3)
        c.out("")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print(f"wrote {a.out}")


if __name__ == "__main__":
    main()
