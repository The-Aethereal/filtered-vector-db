"""Unfiltered scaling table (markdown) + optional chart from graph_diag / hnswlib_ref JSONs.

    python scripts/plot_scaling.py --dir results/scaling [--ef 100] [--md out.md] [--png out.png]

Reads <dir>/ours_n*.json (and hnswlib_n*.json if present); one row per N: build seconds, peak RSS,
recall@10 and QPS at the chosen ef. The chart needs matplotlib and is skipped without it.
Numbers come only from the JSON files.
"""
import argparse
import glob
import json
import os
import re


def load(dirname, prefix):
    rows = {}
    for p in glob.glob(os.path.join(dirname, f"{prefix}_n*.json")):
        m = re.search(r"_n(\d+)\.json$", p)
        if m:
            with open(p) as f:
                rows[int(m.group(1))] = json.load(f)
    return dict(sorted(rows.items()))


def at_ef(doc, ef):
    for pt in doc.get("points", []):
        if pt.get("ef") == ef:
            return pt
    return None


def fmt(v, spec):
    return "-" if v is None else format(v, spec)


def table(series, ef):
    names = list(series)
    ns = sorted({n for s in series.values() for n in s})
    cols = ["N"]
    for nm in names:
        cols += [f"{nm} build s", f"{nm} RSS MiB", f"{nm} recall@10 (ef={ef})", f"{nm} QPS"]
    lines = ["| " + " | ".join(cols) + " |", "|" + "---|" * len(cols)]
    for n in ns:
        cells = [f"{n:,}"]
        for nm in names:
            d = series[nm].get(n)
            if d is None:
                cells += ["-"] * 4
                continue
            pt = at_ef(d, ef) or {}
            b = d.get("build", {})
            cells += [fmt(b.get("seconds"), ".1f"), fmt(b.get("peak_rss_mib"), ".0f"),
                      fmt(pt.get("recall"), ".4f"), fmt(pt.get("qps"), ".0f")]
        lines.append("| " + " | ".join(cells) + " |")
    return "\n".join(lines) + "\n"


def chart(series, ef, path):
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        print("matplotlib not available: chart skipped")
        return
    fig, ax = plt.subplots(1, 3, figsize=(13, 3.6))
    for nm, s in series.items():
        ns = sorted(s)
        ax[0].plot(ns, [s[n].get("build", {}).get("seconds") or float("nan") for n in ns], "o-", label=nm)
        ax[1].plot(ns, [(at_ef(s[n], ef) or {}).get("qps", float("nan")) for n in ns], "o-", label=nm)
        ax[2].plot(ns, [(at_ef(s[n], ef) or {}).get("recall", float("nan")) for n in ns], "o-", label=nm)
    for a, t in zip(ax, ["build seconds", f"QPS (ef={ef})", f"recall@10 (ef={ef})"]):
        a.set_xscale("log")
        a.set_xlabel("N")
        a.set_title(t)
        a.grid(alpha=0.3)
    ax[0].set_yscale("log")
    ax[0].legend()
    fig.tight_layout()
    fig.savefig(path, dpi=150)
    print(f"wrote {path}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dir", default="results/scaling")
    ap.add_argument("--ef", type=int, default=100)
    ap.add_argument("--md", default="")
    ap.add_argument("--png", default="")
    a = ap.parse_args()
    series = {"ours": load(a.dir, "ours"), "hnswlib": load(a.dir, "hnswlib")}
    series = {k: v for k, v in series.items() if v}
    if not series:
        raise SystemExit(f"no ours_n*.json / hnswlib_n*.json in {a.dir}")
    md = table(series, a.ef)
    print(md)
    with open(a.md or os.path.join(a.dir, "scaling.md"), "w") as f:
        f.write(md)
    chart(series, a.ef, a.png or os.path.join(a.dir, "scaling.png"))


if __name__ == "__main__":
    main()
