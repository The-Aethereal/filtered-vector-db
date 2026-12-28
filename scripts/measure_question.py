#!/usr/bin/env python3
"""What one paper question costs a user, stage by stage: a new process each time against the website.

  python3 scripts/measure_question.py --url http://127.0.0.1:8000 \
      [--ask "python3 scripts/arxiv/ask.py --db D --data D --bin B --no-compare"]

--ask: a command that answers the question given as its last argument (run three times, the fastest counts).
--url: a running site (python -m web.app); asked 200 different questions, one at a time."""
import argparse
import gzip
import http.client
import json
import shlex
import statistics
import subprocess
import time
import urllib.parse

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("--url", required=True)
ap.add_argument("--ask")
a = ap.parse_args()
old = None
if a.ask:
    times = []
    for _ in range(3):
        t = time.perf_counter()
        subprocess.run(shlex.split(a.ask) + ["teaching robots to pick up objects"], check=True, capture_output=True)
        times.append(time.perf_counter() - t)
    old = min(times) * 1000
    print("a new process per question: %.0f ms (fastest of 3: %s)" % (old, ", ".join("%.1f s" % t for t in times)))
u = urllib.parse.urlsplit(a.url)
c = http.client.HTTPConnection(u.hostname, u.port)
words = "robots learn storms spread music flows brains planets bridges markets forests waves cells games stars".split()
total, inside, engine = [], [], []
for i in range(200):
    text = " ".join([words[i % 15], words[i // 15 % 15], "and", words[(i * 7 + 3) % 15], str(i)])
    t = time.perf_counter()
    c.request("POST", "/api/search", json.dumps({"text": text}), {"Accept-Encoding": "gzip"})
    r = json.loads(gzip.decompress(c.getresponse().read()))
    total.append((time.perf_counter() - t) * 1000)
    inside.append(r["total_ms"])
    engine.append(r["stats"]["ms"])
m = statistics.median
print("the site, median of 200 questions: %.2f ms for the visitor, of which" % m(total))
print("  %.2f ms the vector search\n  %.2f ms the language model and reading 10 papers\n  %.2f ms HTTP, JSON and compression"
      % (m(engine), m(inside) - m(engine), m(total) - m(inside)))
if old:
    print("%.0f times as fast" % (old / m(total)))
