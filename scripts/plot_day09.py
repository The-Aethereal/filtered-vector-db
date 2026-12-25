#!/usr/bin/env python3
"""Day 9: merge results/day09_*.json into results/day09_summary.md (+ day09_recall.png).

Reads day09_<strategy>_<regime>.json (bench_filtered) and day09_components_<regime>.json
(graph_diag --components). Budget-hit points are marked, never hidden: '*' in the table, hollow
red-edged markers in the chart. The chart needs matplotlib; without it the table is still written.
"""
import json
import sys
from pathlib import Path

from plot_style import line

STRATS = ["pre", "post", "strict", "permissive"]
REGIMES = ["indep", "corr"]


def load(path):
    p = Path(path)
    return json.loads(p.read_text()) if p.exists() else None


def main():
    res = Path(sys.argv[1] if len(sys.argv) > 1 else "results")
    rows = []  # one dict per (regime, strategy, t)
    comps = {}
    for r in REGIMES:
        c = load(res / f"day09_components_{r}.json")
        if c:
            for p in c["points"]:
                comps[(r, p["t"])] = p
        for s in STRATS:
            b = load(res / f"day09_{s}_{r}.json")
            if not b:
                continue
            for p in b["points"]:
                c = comps.get((r, p["t"]), {})
                rows.append({"regime": r, "strategy": s, "t": p["t"], "s": p["mean_card"] / b["params"]["n"],
                             "recall": p["recall"], "qps": p["qps"], "mean_dc": p["mean_dc"],
                             "budget": p["budget_hit_rate"], "fallback": p["fallback_rate"],
                             "components": c.get("components"), "largest": c.get("largest_frac"),
                             "reach": c.get("reach_frac"), "dbar_s": c.get("d_bar_s"),
                             "inv_dbar": c.get("inv_d_bar")})
    if not rows:
        sys.exit(f"no day09_*.json found in {res}/ (run scripts/sweep_day09.sh first)")
    rows.sort(key=lambda x: (x["regime"], x["t"], STRATS.index(x["strategy"])))

    def f(v, fmt):
        return "-" if v is None else format(v, fmt)

    lines = ["# Day 9 sweep summary", "",
             "`*` = budget hit in at least one query (recall/QPS of that point are for a truncated search).",
             "components / largest_frac / reach_frac / d̄·s come from `graph_diag --components`",
             "(reach_frac = fraction of S reached by BFS from the greedy-descent entry; strict-traversal semantics).", "",
             "| regime | t | s | strategy | recall | qps | mean_dc | budget_hit_rate | fallback_rate "
             "| components | largest_frac | reach_frac | d̄·s |",
             "|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for x in rows:
        mark = "*" if x["budget"] > 0 else ""
        lines.append(f"| {x['regime']} | {x['t']} | {x['s']:.5f} | {x['strategy']} | {x['recall']:.4f}{mark} "
                     f"| {x['qps']:.0f} | {x['mean_dc']:.0f} | {x['budget']:.3f} | {x['fallback']:.3f} "
                     f"| {f(x['components'], '.1f')} | {f(x['largest'], '.3f')} | {f(x['reach'], '.3f')} "
                     f"| {f(x['dbar_s'], '.2f')} |")
    inv = next((x["inv_dbar"] for x in rows if x["inv_dbar"]), None)
    if inv:
        lines += ["", f"Knee reference: 1/d̄ = {inv:.4f} (strict recall should fall where s drops below it)."]
    (res / "day09_summary.md").write_text("\n".join(lines) + "\n")
    print(f"wrote {res / 'day09_summary.md'}")

    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        sys.exit("matplotlib is not installed: day09_recall.png not written (table is in day09_summary.md). "
                 "Install it (pip install matplotlib) if you want the chart.")
    fig, axes = plt.subplots(1, len(REGIMES), figsize=(6 * len(REGIMES), 4.5), sharey=True)
    for ax, r in zip(axes, REGIMES):
        for s in STRATS:
            pts = sorted((x for x in rows if x["regime"] == r and x["strategy"] == s), key=lambda x: x["s"])
            if not pts:
                continue
            ax.plot([p["s"] for p in pts], [p["recall"] for p in pts], **line(s, 5))
            hit = [p for p in pts if p["budget"] > 0]
            ax.plot([p["s"] for p in hit], [p["recall"] for p in hit], "o", ms=11, mfc="none",
                    mec="red", mew=1.5, label="budget hit" if s == STRATS[-1] else None)
        reach = sorted({(x["s"], x["reach"]) for x in rows if x["regime"] == r and x["reach"] is not None})
        if reach:
            ax.plot([p[0] for p in reach], [p[1] for p in reach], "k--s", ms=4, label="reach_frac (strict)")
        if inv:
            ax.axvline(inv, color="gray", ls=":", label="1/d̄")
        ax.set_xscale("log")
        ax.set_xlabel("selectivity s")
        ax.set_title(r)
        ax.grid(alpha=0.3)
    axes[0].set_ylabel("recall@10 / reachable fraction")
    axes[0].legend(fontsize=8)
    fig.tight_layout()
    fig.savefig(res / "day09_recall.png", dpi=130)
    print(f"wrote {res / 'day09_recall.png'}")


if __name__ == "__main__":
    main()
