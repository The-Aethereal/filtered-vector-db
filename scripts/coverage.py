#!/usr/bin/env python3
"""Line coverage of src/ by the whole test suite, with nothing but gcc's gcov.

  python3 scripts/coverage.py [--build build/coverage] [--missing src/db/db.cc]

Configures and builds with --coverage, runs ctest, and merges what every program covered."""
import argparse
import collections
import gzip
import json
import os
import subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("--build", default="build/coverage")
ap.add_argument("--jobs", type=int, default=8)
ap.add_argument("--missing", help="also list the lines of this file that no test runs")
ap.add_argument("cmake", nargs="*", help="extra arguments for cmake, after --")
a = ap.parse_args()
os.chdir(ROOT)
run = lambda *c, **k: subprocess.run(c, check=True, stdout=subprocess.DEVNULL, **k)  # noqa: E731
run("cmake", "-S", ".", "-B", a.build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Debug", "-DVECDB_BUILD_BENCH=OFF",
    "-DCMAKE_CXX_FLAGS=--coverage -fprofile-update=atomic", *a.cmake)
run("cmake", "--build", a.build, "-j", str(a.jobs))
notes = [os.path.join(d, f) for d, _, fs in os.walk(a.build) for f in fs if f.endswith(".gcno") and "_deps" not in d]
for n in notes:
    if os.path.exists(n[:-5] + ".gcda"):
        os.remove(n[:-5] + ".gcda")
subprocess.run(["ctest", "--test-dir", a.build, "-j", str(a.jobs), "--output-on-failure"], check=True, stdout=subprocess.DEVNULL)
hits = collections.defaultdict(lambda: collections.defaultdict(int))
for n in notes:
    if not os.path.exists(n[:-5] + ".gcda"):
        continue
    out = subprocess.run(["gcov", "--json-format", "--stdout", n], capture_output=True).stdout
    for doc in out.splitlines():
        for f in json.loads(doc if doc[:1] == b"{" else gzip.decompress(doc))["files"]:
            path = os.path.relpath(os.path.join(ROOT, f["file"]), ROOT)
            if path.startswith("src/"):
                for line in f["lines"]:
                    hits[path][line["line_number"]] += line["count"]
total = covered = 0
for path in sorted(hits):
    lines = hits[path]
    c = sum(v > 0 for v in lines.values())
    total, covered = total + len(lines), covered + c
    print("%-34s %5d / %-5d %5.1f %%" % (path, c, len(lines), 100 * c / len(lines)))
print("%-34s %5d / %-5d %5.2f %%" % ("src/", covered, total, 100 * covered / total))
if a.missing:
    print("not run in %s:" % a.missing, sorted(n for n, v in hits[a.missing].items() if not v))
