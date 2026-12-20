#!/usr/bin/env python3
"""Summarise the SIFT100k M x efC sweep (JSONs from scripts/param_sweep.sh).

Usage: python3 scripts/plot_param_sweep.py [results/param_sweep] [--out DIR]
Writes DIR/param_sweep.md (recall/QPS curve table, build time + RSS table) and, if matplotlib
is importable, DIR/param_sweep.png (recall@10 vs QPS per (M, efC) + build time/RSS vs M).
Standard library only (matplotlib optional).
"""
import argparse
import glob
import json
import os
import sys


def load(d):
    cells = []
    for p in sorted(glob.glob(os.path.join(d, "*.json"))):
        try:
            j = json.load(open(p))
            cells.append({
                "M": j["params"]["M"], "efc": j["params"]["ef_construction"],
                "build_s": j["build"]["seconds"], "rss": j["build"]["peak_rss_mib"],
                "points": sorted(j["points"], key=lambda x: x["ef"]),
            })
        except (KeyError, ValueError, OSError) as e:
            print(f"skip {p}: {e}", file=sys.stderr)
    cells.sort(key=lambda c: (c["M"], c["efc"]))
    return cells


def qps_at(points, target):
    """QPS of the cheapest ef reaching recall >= target, else None."""
    for p in points:
        if p["recall"] >= target:
            return p["qps"]
    return None


def fmt(x, f="%.0f"):
    return "-" if x is None else f % x


def markdown(cells):
    L = ["# SIFT100k parameter sweep (M x efC)", ""]
    L += ["## Build time and memory", "",
          "| M | efC | build s | peak RSS MiB | QPS @ recall>=0.90 | QPS @ recall>=0.95 |",
          "|--:|--:|--:|--:|--:|--:|"]
    for c in cells:
        L.append(f"| {c['M']} | {c['efc']} | {c['build_s']:.1f} | {c['rss']:.0f} | "
                 f"{fmt(qps_at(c['points'], 0.90))} | {fmt(qps_at(c['points'], 0.95))} |")
    L += ["", "## Recall@10 vs QPS (per ef)", ""]
    for c in cells:
        L += [f"### M={c['M']}, efC={c['efc']}", "", "| ef | recall@10 | QPS | mean DC |",
              "|--:|--:|--:|--:|"]
        for p in c["points"]:
            L.append(f"| {p['ef']} | {p['recall']:.4f} | {p['qps']:.0f} | {p['mean_dc']:.0f} |")
        L.append("")
    return "\n".join(L)


def chart(cells, path):
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        print("matplotlib not available: markdown only", file=sys.stderr)
        return False
    Ms = sorted({c["M"] for c in cells})
    efcs = sorted({c["efc"] for c in cells})
    colors = dict(zip(efcs, ["#1f77b4", "#ff7f0e", "#2ca02c", "#d62728", "#9467bd"]))
    fig, axs = plt.subplots(1, len(Ms) + 1, figsize=(4.5 * (len(Ms) + 1), 4))
    for ax, M in zip(axs, Ms):
        for c in cells:
            if c["M"] != M:
                continue
            ax.plot([p["recall"] for p in c["points"]], [p["qps"] for p in c["points"]],
                    "o-", color=colors[c["efc"]], label=f"efC={c['efc']}")
        ax.set(title=f"M={M}", xlabel="recall@10", ylabel="QPS", yscale="log")
        ax.grid(alpha=0.3)
        ax.legend()
    ax = axs[-1]
    for efc in efcs:
        sub = [c for c in cells if c["efc"] == efc]
        ax.plot([c["M"] for c in sub], [c["build_s"] for c in sub], "o-", color=colors[efc],
                label=f"build s, efC={efc}")
    ax.set(title="build time vs M", xlabel="M", ylabel="seconds")
    ax2 = ax.twinx()
    best = {}
    for c in cells:
        best[c["M"]] = max(best.get(c["M"], 0), c["rss"])
    ax2.plot(list(best), list(best.values()), "k--s", label="peak RSS MiB")
    ax2.set_ylabel("peak RSS MiB")
    ax.legend(loc="upper left", fontsize=7)
    ax2.legend(loc="lower right", fontsize=7)
    fig.tight_layout()
    fig.savefig(path, dpi=130)
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dir", nargs="?", default="results/param_sweep")
    ap.add_argument("--out", default=None, help="output dir (default: the input dir)")
    a = ap.parse_args()
    cells = load(a.dir)
    if not cells:
        sys.exit(f"no usable JSON in {a.dir}")
    out = a.out or a.dir
    os.makedirs(out, exist_ok=True)
    md = os.path.join(out, "param_sweep.md")
    with open(md, "w") as f:
        f.write(markdown(cells))
    print("wrote", md)
    png = os.path.join(out, "param_sweep.png")
    if chart(cells, png):
        print("wrote", png)


if __name__ == "__main__":
    main()
