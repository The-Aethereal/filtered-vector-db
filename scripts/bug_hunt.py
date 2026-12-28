#!/usr/bin/env python3
"""Attacks the engine through Python and the CLI, the way a careless or hostile user would (about a minute).

  python3 scripts/bug_hunt.py --lib build/release/libvecdb_c.so --cli build/release/vecdb [--only full_disk,...]

Every check prints ok or BUG with what happened. It never touches a real database: everything lives in a temporary
directory, and the full disk is a 32 MB tmpfs in a private mount namespace. Findings: docs/BUG_HUNT.md."""
import argparse
import os
import random
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
bugs = 0


def report(ok, name, detail=""):
    global bugs
    bugs += not ok
    print(("ok   " if ok else "BUG  ") + name + (": " + detail if detail else ""), flush=True)


def child(code, *args, **kw):
    """Runs Python code with the binding imported; a crash of the library cannot take this script down."""
    return subprocess.run([sys.executable, "-c", "import sys, os\nsys.path.insert(0, %r)\nimport vecdb\n%s"
                           % (os.path.join(ROOT, "python"), code), *map(str, args)], capture_output=True, text=True,
                          timeout=120, **kw)


def python_input(t, a):
    """Any argument of a wrong type or size must raise VecDBError, TypeError or ValueError and never crash."""
    code = r'''
d = sys.argv[1]
nan, inf = float("nan"), float("inf")
odd = [None, "", "x", b"x", -1, 2**31, 2**32, 2**64, 2**70, 1.5, nan, inf, [], [1], ["a"], {}, {"a": 1}, object(), True, "a\0b", "\ud800", (1, 2, 3, 4, 5)]
good = [1.0, 2.0, 3.0]
db = vecdb.VecDB(d, 3, ["year", "cat"], sync="none")
for i in range(50): db.insert(i, [i, 1, 2], {"year": i, "cat": i % 3})
fine = (vecdb.VecDBError, TypeError, ValueError)
wrong = []
def attempt(name, f):
    try: f()
    except fine: pass
    except BaseException as e: wrong.append("%s -> %s: %s" % (name, type(e).__name__, str(e)[:80]))
for o in odd:
    r = repr(o)[:20]
    attempt("insert id " + r, lambda: db.insert(o, good))
    attempt("insert vec " + r, lambda: db.insert(900, o))
    attempt("insert vec item " + r, lambda: db.insert(901, [o, 1, 2]))
    attempt("insert attrs " + r, lambda: db.insert(902, good, o))
    attempt("insert attr key " + r, lambda: db.insert(903, good, {o: 1} if o.__hash__ else o))
    attempt("insert attr value " + r, lambda: db.insert(904, good, {"year": o}))
    attempt("remove " + r, lambda: db.remove(o))
    attempt("search q " + r, lambda: db.search(o))
    attempt("search k " + r, lambda: db.search(good, o))
    attempt("search filter " + r, lambda: db.search(good, 3, o))
    attempt("search strategy " + r, lambda: db.search(good, 3, None, o))
    attempt("search ef " + r, lambda: db.search(good, 3, None, "auto", o))
    attempt("get_vector " + r, lambda: db.get_vector(o))
    attempt("open path " + r, lambda: vecdb.VecDB(o) if not isinstance(o, (int, float)) else None)
    attempt("open dim " + r, lambda: vecdb.VecDB(d + "x", o).close())
    attempt("open attrs " + r, lambda: vecdb.VecDB(d + "y", 3, o).close())
    attempt("open attr name " + r, lambda: vecdb.VecDB(d + "z", 3, [o]).close())
    attempt("open metric " + r, lambda: vecdb.VecDB(d + "w", 3, [], o).close())
print("\n".join(wrong)); print("LIVE", len(db.search([1, 1, 2], 1)))
'''
    p = child(code, t + "/py")
    lines = p.stdout.strip().split("\n")
    report("\ufffd" not in p.stderr and p.returncode == 0 and lines[-1] == "LIVE 1", "python survives wrong arguments", "exit %d %s" % (p.returncode, p.stderr[-300:]))
    for line in lines[:-1]:
        if line:
            report(False, "python argument", line)


def filters(t, a):
    """Random filter texts: either a clear error or the same ids as Python evaluates itself."""
    code = r'''
import random
db = vecdb.VecDB(sys.argv[1], 2, ["a", "b"], sync="none")
r = random.Random(5); rows = []
for i in range(400):
    v = {k: r.randrange(6) for k in ("a", "b") if r.random() < .9}; rows.append(v); db.insert(i, [r.random(), r.random()], v)
def make(depth):
    x = r.random()
    if depth == 0 or x < .4:
        k = r.choice("ab"); n = r.randrange(7); m = r.randrange(7)
        return r.choice([("%s = %d" % (k, n), lambda v: v.get(k) == n), ("%s != %d" % (k, n), lambda v: v.get(k) != n),
                         ("%s < %d" % (k, n), lambda v: k in v and v[k] < n), ("%s >= %d" % (k, n), lambda v: k in v and v[k] >= n),
                         ("%s <= %d" % (k, n), lambda v: k in v and v[k] <= n), ("%s > %d" % (k, n), lambda v: k in v and v[k] > n),
                         ("%s IN [%d, %d]" % (k, n, m), lambda v: v.get(k) in (n, m)),
                         ("%s BETWEEN %d AND %d" % (k, min(n, m), max(n, m)), lambda v: k in v and min(n, m) <= v[k] <= max(n, m))])
    l, rr = make(depth - 1), make(depth - 1)
    if x < .6: return ("(%s AND %s)" % (l[0], rr[0]), lambda v: l[1](v) and rr[1](v))
    if x < .8: return ("(%s OR %s)" % (l[0], rr[0]), lambda v: l[1](v) or rr[1](v))
    return ("NOT (%s)" % l[0], lambda v: not l[1](v))
bad = 0
for _ in range(1500):
    text, f = make(3); want = {i for i, v in enumerate(rows) if f(v)}
    for s in ("pre", "auto"):
        got = {i for i, _ in db.search([.5, .5], 400, text, s)}
        if got != want: bad += 1; print("WRONG", s, text, len(got), len(want))
alphabet = ["a", "b", "=", "<", ">=", "!=", "!", "IN", "[", "]", "(", ")", "AND", "OR", "NOT", "BETWEEN", "1", "99999999999", "..", ",", "\0", "é", "'", "-", " "]
for _ in range(20000):
    text = " ".join(r.choice(alphabet) for _ in range(r.randrange(1, 12)))
    try: db.search([.5, .5], 3, text)
    except vecdb.VecDBError: pass
try: db.search([.5, .5], 3, "(" * 100000)
except vecdb.VecDBError: pass
try: db.search([.5, .5], 3, " OR ".join(["a = 1"] * 100000))
except vecdb.VecDBError: pass
print("DONE", bad)
'''
    p = child(code, t + "/filters")
    report(p.stdout.strip().endswith("DONE 0"), "random filters agree with a direct evaluation", (p.stdout[-300:] + p.stderr[-300:]).strip())


def cli_input(t, a):
    def run(*args):
        return subprocess.run([a.cli, *args], capture_output=True, text=True, timeout=60, errors="backslashreplace")
    d = t + "/cli"
    run("create", "--dir", d, "--dim", "3", "--attrs", "x,y")
    for i in range(5):
        run("insert", "--dir", d, "--id", str(i), "--vec", "%d,1,2" % i, "--attr", "x=%d" % i)
    odd = ["", "-1", "abc", "1e400", "nan", "99999999999999999999999", "1,2", "1,2,3,4", "1,,2,3", "1;2;3", "\t", "x=1", "x=", "=1", "../..", "é"]
    flags = {"insert": ["id", "vec", "attr"], "search": ["vec", "k", "filter", "strategy", "ef", "query-file", "row"], "delete": ["id"],
             "create": ["dim", "attrs", "metric", "M", "efc"], "load": ["file", "attrs", "limit", "first-id"], "stats": [], "compact": []}
    good = {"id": "77", "vec": "1,2,3", "dim": "3", "file": "/dev/null", "query-file": "/dev/null"}
    n = 0
    for cmd, names in flags.items():
        for name in names:
            for v in odd:
                args = {k: good[k] for k in names if k in good and not (cmd == "search" and k == "query-file")}
                args[name] = v
                target = d if cmd != "create" else "%s/new%d" % (t, n)
                p = run(cmd, "--dir", target, *[x for k, y in args.items() for x in ("--" + k, y)])
                n += 1
                if p.returncode not in (0, 1, 2) or (p.returncode and not p.stderr.strip()):
                    report(False, "cli %s --%s %r" % (cmd, name, v), "exit %d, %s" % (p.returncode, p.stderr.strip()[-160:] or "no message"))
    p = run("search", "--dir", d, "--vec", "1,2,3", "--k", "18446744073709551615")
    report(p.returncode in (0, 2), "cli search with the largest k", "exit %d %s" % (p.returncode, p.stderr[-200:].strip()))
    p = run("search", "--dir", d, "--vec", "1,2,3", "--unknown", "1")
    report(p.returncode == 2, "cli refuses a misspelled flag", "exit %d" % p.returncode)
    report(run("stats", "--dir", d).stdout.count("live") == 1, "cli database still opens after %d broken commands" % n)


def twice(t, a):
    code = r'''
db = vecdb.VecDB(sys.argv[1], 2, sync="none"); db.insert(1, [1, 2])
try: vecdb.VecDB(sys.argv[1]); print("OPENED TWICE")
except vecdb.VecDBError as e: print("same process:", e)
import subprocess
p = subprocess.run([sys.argv[2], "stats", "--dir", sys.argv[1]], capture_output=True, text=True); print("other process:", p.returncode, p.stderr.strip())
db.insert(2, [3, 4]); print("LIVE", db.stats()["live"])
'''
    out = child(code, t + "/twice", a.cli).stdout
    report("OPENED" not in out and "LIVE 2" in out and "other process: 1" in out, "one database cannot be opened twice", " | ".join(out.split("\n")))
    d = t + "/readonly"
    child("vecdb.VecDB(sys.argv[1], 2).insert(1, [1, 2])", d)
    os.chmod(d, 0o555)
    p = child("vecdb.VecDB(sys.argv[1])", d)
    os.chmod(d, 0o755)
    report("VecDBError" in p.stderr, "a directory without write permission", p.stderr.strip().split("\n")[-1][-200:])


FULL = r'''
import errno, shutil
d = sys.argv[1] + "/db"
db = vecdb.VecDB(d, 64, ["a"], sync="every_record")
acked = 0; error = None
try:
    for i in range(100000):
        db.insert(i, [i % 97, i % 89] + [i] * 62, {"a": i % 5}); acked += 1
        if i == 2000: db.checkpoint()
except vecdb.VecDBError as e: error = str(e)
print("ACKED", acked, "ERROR", error)
for name, f in (("search", lambda: db.search([1] * 64, 3)), ("insert", lambda: db.insert(10**6, [1] * 64)), ("checkpoint", db.checkpoint)):
    try: f(); print(name, "worked")
    except vecdb.VecDBError as e: print(name, "refused:", e)
db.close()
try: vecdb.VecDB(d).close(); print("REOPEN on the full disk worked")
except vecdb.VecDBError as e: print("REOPEN on the full disk:", e)
os.remove(sys.argv[1] + "/ballast")
db = vecdb.VecDB(d); live = db.stats()["live"]
print("RECOVERED", live, "of", acked, "lost" if live < acked else "none lost", "extra", live - acked)
got = {i for i, _ in db.search([0] * 64, live, strategy="pre")}
print("IDS", got >= set(range(acked)))
db.insert(10**6, [1] * 64); db.checkpoint(); db.compact() if hasattr(db, "compact") else None; print("USABLE")
# a checkpoint that does not fit must leave the database usable
open(sys.argv[1] + "/ballast", "wb").write(b"x" * 100)
free = os.statvfs(sys.argv[1]); fill = free.f_bavail * free.f_frsize - 40000
open(sys.argv[1] + "/ballast", "wb").write(b"x" * max(0, fill))
try: db.checkpoint(); print("CHECKPOINT fitted")
except vecdb.VecDBError as e: print("CHECKPOINT refused:", e)
print("SEARCH after it", len(db.search([1] * 64, 3)), "TMP LEFT", [f for f in os.listdir(d) if "tmp" in f])
'''


def full_disk(t, a):
    mount = t + "/small"
    os.makedirs(mount)
    script = t + "/full.py"
    with open(script, "w") as f:
        f.write("import sys, os\nsys.path.insert(0, %r)\nimport vecdb\n%s" % (os.path.join(ROOT, "python"), FULL))
    p = subprocess.run(["unshare", "-Urm", "sh", "-c", 'mount -t tmpfs -o size=32m tmpfs "$1" && head -c 27777216 /dev/zero > "$1/ballast" && exec "$2" "$3" "$1"',
                        "sh", mount, sys.executable, script], capture_output=True, text=True, timeout=300)
    out = p.stdout
    ok = "none lost" in out and "IDS True" in out and "USABLE" in out and "SEARCH after it 3 TMP LEFT []" in out and p.returncode == 0
    report(ok, "full disk", "\n       " + "\n       ".join((out + p.stderr[-600:]).strip().split("\n")))


def kill_and_mix(t, a):
    """Four searching threads and one writer, killed at a random moment; then every acknowledged row must be there."""
    code = r'''
import threading, random
d = sys.argv[1]
db = vecdb.VecDB(d, 8, ["g"], sync="none") if not os.path.exists(d) else vecdb.VecDB(d, sync="none")
def search():
    r = random.Random()
    while True:
        g = r.randrange(5); q = [r.random() for _ in range(8)]
        exact = db.search(q, 5, "g = %d" % g, "pre"); fast = db.search(q, 5, "g = %d" % g)
        if [x[1] for x in fast] != sorted(x[1] for x in fast) or any(i % 5 != g for i, _ in exact + fast): os.write(1, b"WRONG RESULT\n")
for _ in range(4): threading.Thread(target=search, daemon=True).start()
i = int(sys.argv[2])
r = random.Random(i)
while True:
    db.insert(i, [((i * 7919 + k * 104729) % 1000) / 1000 for k in range(8)], {"g": i % 5}); os.write(1, b"+%d\n" % i)
    if i % 10 == 9 and i - 5 >= int(sys.argv[2]): db.remove(i - 5); os.write(1, b"-%d\n" % (i - 5))
    if i % 400 == 399: db.checkpoint()
    i += 1
'''
    d, start, live, rng = t + "/kill", 0, set(), random.Random(1)
    for _ in range(12):
        p = subprocess.Popen([sys.executable, "-c", "import sys, os\nsys.path.insert(0, %r)\nimport vecdb\n%s" % (os.path.join(ROOT, "python"), code), d, str(start)],
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        threading.Timer(rng.uniform(0.3, 1.5), p.send_signal, (signal.SIGKILL,)).start()
        out, err = p.communicate()
        if "WRONG" in out or err.strip():
            return report(False, "searches during writes", (out[-100:] + err)[-300:])
        for n in re.findall(r"^([+-]\d+)$", out, re.M):
            start = max(start, int(n[1:]) + 1)
            (live.add if n[0] == "+" else live.discard)(int(n[1:]))
        start += 5  # ids in flight may or may not exist
        c = child("db = vecdb.VecDB(sys.argv[1]); n = db.stats()['live']; print(' '.join(str(i) for i, _ in db.search([0.5] * 8, n, strategy='pre')))", d)
        got = {int(x) for x in c.stdout.split()}
        flying = {start - 5 + k for k in range(-1, 5)} | {start - 11 + k for k in range(6)}
        if (live - got) - flying or (got - live) - flying:
            return report(False, "kill -9 during searches and writes", "missing %s extra %s %s" % (sorted(live - got)[:5], sorted(got - live)[:5], c.stderr[-200:]))
        live = got
    report(True, "12 kill -9 during searches and writes", "%d rows, every acknowledged change kept" % len(live))


CHECKS = [python_input, filters, cli_input, twice, full_disk, kill_and_mix]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--lib", required=True)
    ap.add_argument("--cli", required=True)
    ap.add_argument("--only", default=",".join(c.__name__ for c in CHECKS))
    a = ap.parse_args()
    os.environ["VECDB_LIB"] = os.path.abspath(a.lib)
    a.cli = os.path.abspath(a.cli)
    for check in CHECKS:
        if check.__name__ in a.only.split(","):
            t, t0 = tempfile.mkdtemp(prefix="hunt_"), time.time()
            try:
                check(t, a)
            except Exception as e:  # a check that dies is a finding too
                report(False, check.__name__, "%s: %s" % (type(e).__name__, str(e)[-400:]))
            shutil.rmtree(t, ignore_errors=True)
            print("     (%s: %.0f s)" % (check.__name__, time.time() - t0), flush=True)
    print("%d findings" % bugs)
    sys.exit(bugs > 0)


if __name__ == "__main__":
    main()
