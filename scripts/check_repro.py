#!/usr/bin/env python3
"""Compare benchmark JSON files against committed reference numbers.

  check_repro.py --reference results/reference/repro_reference.json RUN.json [RUN.json ...]
  check_repro.py --bless results/reference/repro_reference.json RUN.json [...]   (write a reference)

A point is keyed by (dataset, strategy, regime, t, ef). Recall must match the reference within
--recall-tol (default 0.005); a miss is a FAIL. QPS is reported with its relative change but never
gates (QPS depends on the machine). A reference point missing from the runs is a FAIL; a run point
missing from the reference is only reported. An empty reference is an error (bless it first).
Exit code: 0 = reproduced, 1 = not reproduced, 2 = usage / input error.
"""
import argparse
import json
import sys


def load_points(paths):
    pts = {}
    for p in paths:
        with open(p) as f:
            doc = json.load(f)
        par = doc["params"]
        for pt in doc["points"]:
            key = "%s|%s|%s|t=%d|ef=%d" % (par["dataset"], par["strategy"], pt["regime"], pt["t"], pt.get("ef", par["ef"]))
            pts[key] = {"recall": pt["recall"], "qps": pt["qps"], "queries": par["queries"]}
    return pts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("runs", nargs="+")
    ap.add_argument("--reference")
    ap.add_argument("--bless")
    ap.add_argument("--recall-tol", type=float, default=0.005)
    a = ap.parse_args()
    try:
        runs = load_points(a.runs)
    except (OSError, KeyError, ValueError) as e:
        print("check_repro: bad run file: %s" % e, file=sys.stderr)
        return 2
    if a.bless:
        with open(a.bless, "w") as f:
            json.dump({"note": "reference numbers; regenerate with check_repro.py --bless",
                       "points": runs}, f, indent=2, sort_keys=True)
            f.write("\n")
        print("wrote %s (%d points)" % (a.bless, len(runs)))
        return 0
    if not a.reference:
        print("check_repro: need --reference or --bless", file=sys.stderr)
        return 2
    try:
        with open(a.reference) as f:
            ref = json.load(f)["points"]
    except (OSError, KeyError, ValueError) as e:
        print("check_repro: bad reference: %s" % e, file=sys.stderr)
        return 2
    if not ref:
        print("check_repro: reference is empty; run once and use --bless to create it", file=sys.stderr)
        return 2
    fails = 0
    print("%-44s %9s %9s %8s %10s %10s %8s" % ("point", "ref_rec", "run_rec", "d_rec", "ref_qps", "run_qps", "qps_%"))
    for key in sorted(ref):
        r = ref[key]
        if key not in runs:
            print("%-44s MISSING from runs  FAIL" % key)
            fails += 1
            continue
        x = runs[key]
        d = x["recall"] - r["recall"]
        ok = abs(d) <= a.recall_tol
        rel = 100.0 * (x["qps"] - r["qps"]) / r["qps"] if r["qps"] else float("nan")
        print("%-44s %9.4f %9.4f %+8.4f %10.1f %10.1f %+7.1f%% %s" %
              (key, r["recall"], x["recall"], d, r["qps"], x["qps"], rel, "ok" if ok else "FAIL"))
        fails += 0 if ok else 1
    for key in sorted(set(runs) - set(ref)):
        print("%-44s not in reference (ignored)" % key)
    print("REPRODUCED" if fails == 0 else "NOT REPRODUCED (%d recall point(s) out of +-%.4f)" % (fails, a.recall_tol))
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
