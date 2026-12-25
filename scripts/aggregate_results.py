#!/usr/bin/env python3
"""Aggregate bench_filtered JSONs (scripts/final_bench.sh) into summary.csv, summary.md and charts.

Usage: python3 scripts/aggregate_results.py results/final/<date> [--min-recalls 0.9,0.95]
       python3 scripts/aggregate_results.py results/final/<date> --charts-only   # from summary.csv
Numbers come only from the JSON files. matplotlib is optional (charts skipped without it).
"""
import csv, glob, json, os, statistics as st, sys
from collections import defaultdict

from plot_style import REGIME_TITLE, line

STRATS = ["brute", "pre", "post", "strict", "permissive", "auto"]
REGIMES = ["indep", "corr", "anti"]


def load(d):
    rows = []
    for f in sorted(glob.glob(os.path.join(d, "*_r[0-9]*.json"))):
        try:
            j = json.load(open(f))
        except (OSError, ValueError) as e:
            print(f"skip {f}: {e}", file=sys.stderr)
            continue
        p, run = j.get("params", {}), j.get("run", {})
        for pt in j.get("points", []):
            rows.append(dict(dataset=p.get("dataset"), n=p.get("n"), strategy=p.get("strategy"),
                             ef=(pt.get("ef", p.get("ef")) if p.get("strategy") not in ("brute", "pre") else 0),
                             regime=pt["regime"], t=pt["t"], recall=pt["recall"], qps=pt["qps"],
                             mean_dc=pt["mean_dc"], mean_card=pt["mean_card"],
                             budget=pt.get("budget_hit_rate", 0.0), fallback=pt.get("fallback_rate", 0.0),
                             commit=run.get("commit"), dirty=run.get("dirty"), host=run.get("host")))
    return rows


def aggregate(rows):
    g = defaultdict(list)
    for r in rows:
        g[(r["dataset"], r["strategy"], r["regime"], r["t"], r["ef"])].append(r)
    out = []
    for (ds, s, rg, t, ef), rs in g.items():
        q = [r["qps"] for r in rs]
        med = st.median(q)
        spread = (max(q) - min(q)) / med if med else 0.0
        m = lambda k: st.median(r[k] for r in rs)
        out.append(dict(dataset=ds, strategy=s, regime=rg, t=t, ef=ef, reps=len(rs),
                        n=rs[0]["n"], recall10=m("recall"), qps=med, qps_min=min(q), qps_max=max(q),
                        spread_pct=100 * spread, flag=">5%" if spread > 0.05 else "",
                        mean_dc=m("mean_dc"), mean_card=m("mean_card"),
                        selectivity=m("mean_card") / rs[0]["n"] if rs[0]["n"] else 0,
                        budget_hit_rate=m("budget"), fallback_rate=m("fallback"),
                        commits=",".join(sorted({str(r["commit"]) + ("*" if r["dirty"] else "") for r in rs}))))
    key = lambda r: (r["dataset"], STRATS.index(r["strategy"]) if r["strategy"] in STRATS else 99,
                     REGIMES.index(r["regime"]) if r["regime"] in REGIMES else 99, r["t"], r["ef"])
    return sorted(out, key=key)


def pareto(points):  # points: (recall, qps); keep non-dominated, sorted by recall
    best, out = -1.0, []
    for rc, q in sorted(points, key=lambda x: (-x[0], -x[1])):
        if q > best:
            out.append((rc, q)); best = q
    return sorted(out)


def best_at(agg, thr):
    """(dataset, strategy, regime, t) -> best median QPS among configs with median recall >= thr."""
    b = {}
    for r in agg:
        if r["recall10"] >= thr:
            k = (r["dataset"], r["strategy"], r["regime"], r["t"])
            if k not in b or r["qps"] > b[k]["qps"]:
                b[k] = r
    return b


def write_csv(agg, path):
    if not agg:
        return
    with open(path, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(agg[0].keys()))
        w.writeheader()
        for r in agg:
            w.writerow({k: (f"{v:.4f}" if isinstance(v, float) else v) for k, v in r.items()})


def read_csv(path):
    """summary.csv back into the rows charts() needs."""
    num = ("t", "ef", "recall10", "qps", "selectivity")
    with open(path, newline="") as f:
        return [{k: (float(v) if k in num else v) for k, v in r.items()} for r in csv.DictReader(f)]


def md_table(hdr, rows):
    return "\n".join(["| " + " | ".join(hdr) + " |", "|" + "---|" * len(hdr)] +
                     ["| " + " | ".join(map(str, r)) + " |" for r in rows])


def write_md(agg, thrs, path, meta):
    L = ["# Final benchmark summary", ""]
    if meta:
        L += [f"Run: `{json.dumps(meta)}`", ""]
    L += ["Median over repetitions; recall = Recall@10; QPS = single thread. Spread flag: (max-min)/median > 5%.", ""]
    for thr in thrs:
        b = best_at(agg, thr)
        L += [f"## Best QPS at recall >= {thr}", ""]
        for ds in sorted({k[0] for k in b} | {r["dataset"] for r in agg}):
            L += [f"### {ds}", ""]
            rows = []
            for s in STRATS:
                for rg in REGIMES:
                    cells = []
                    for t in sorted({r["t"] for r in agg}):
                        r = b.get((ds, s, rg, t))
                        cells.append(f"{r['qps']:.0f} (ef {r['ef']})" if r and s != "brute" else
                                     (f"{r['qps']:.0f}" if r else "-"))
                    if any(c != "-" for c in cells):
                        rows.append([s, rg] + cells)
            L += [md_table(["strategy", "regime"] + [f"t={t}" for t in sorted({r['t'] for r in agg})], rows), ""]
    L += ["## All configurations", "",
          md_table(["dataset", "strategy", "regime", "t", "ef", "reps", "recall@10", "QPS (med)", "min-max", "flag",
                    "mean DC", "budget hit", "fallback"],
                   [[r["dataset"], r["strategy"], r["regime"], r["t"], r["ef"] or "-", r["reps"],
                     f"{r['recall10']:.4f}", f"{r['qps']:.0f}", f"{r['qps_min']:.0f}-{r['qps_max']:.0f}", r["flag"],
                     f"{r['mean_dc']:.0f}", f"{r['budget_hit_rate']:.3f}", f"{r['fallback_rate']:.3f}"]
                    for r in agg]), ""]
    open(path, "w").write("\n".join(L))


def charts(agg, thrs, outdir):
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        print("matplotlib not available: charts skipped (see summary.md tables)")
        return
    for ds in sorted({r["dataset"] for r in agg}):
        A = [r for r in agg if r["dataset"] == ds]
        ts = sorted({r["t"] for r in A})
        # Main chart: recall vs QPS Pareto, rows = regime, cols = t
        fig, ax = plt.subplots(len(REGIMES), len(ts), figsize=(3.2 * len(ts), 2.8 * len(REGIMES)), squeeze=False)
        for i, rg in enumerate(REGIMES):
            for j, t in enumerate(ts):
                a = ax[i][j]
                for s in STRATS:
                    pts = [(r["recall10"], r["qps"]) for r in A if r["strategy"] == s and r["regime"] == rg and r["t"] == t]
                    if not pts:
                        continue
                    p = pts[:1] if s == "brute" else pareto(pts)
                    a.plot([x for x, _ in p], [y for _, y in p], **line(s, 3))
                a.set_yscale("log"); a.tick_params(which="both", labelsize=7); a.grid(alpha=0.25, lw=0.6)
                a.set_title(f"{REGIME_TITLE[rg]}, s = {t / 10:g} %", fontsize=8)
                if i == len(REGIMES) - 1: a.set_xlabel("recall@10", fontsize=7)
                if j == 0: a.set_ylabel("QPS", fontsize=7)
        h, l = ax[0][0].get_legend_handles_labels()
        for a in ax.flat:
            hh, ll = a.get_legend_handles_labels()
            if len(ll) > len(l): h, l = hh, ll
        fig.legend(h, l, loc="upper center", ncol=len(l), fontsize=7)
        fig.tight_layout(rect=(0, 0, 1, 0.95)); fig.savefig(os.path.join(outdir, f"pareto_{ds}.png"), dpi=150); plt.close(fig)
        # QPS vs selectivity at recall thresholds
        for thr in thrs:
            b = best_at(A, thr)
            fig, ax = plt.subplots(1, len(REGIMES), figsize=(4 * len(REGIMES), 3.2), squeeze=False)
            for i, rg in enumerate(REGIMES):
                sel = {r["t"]: r["selectivity"] for r in A if r["regime"] == rg}
                for s in STRATS:
                    # nan where the strategy never reaches the recall: a gap, not a line through it
                    pts = [(sel[t], b[(ds, s, rg, t)]["qps"] if (ds, s, rg, t) in b else float("nan")) for t in sorted(sel)]
                    if any(q == q for _, q in pts):
                        ax[0][i].plot(*zip(*pts), **line(s))
                ax[0][i].set_xscale("log"); ax[0][i].set_yscale("log")
                ax[0][i].set_title(REGIME_TITLE[rg], fontsize=10); ax[0][i].set_xlabel("selectivity (share of vectors passing)")
                ax[0][i].grid(alpha=0.25, lw=0.6)
            ax[0][0].set_ylabel(f"QPS at recall@10 >= {thr:g}")
            h, l = max((a.get_legend_handles_labels() for a in ax[0]), key=lambda x: len(x[1]))
            fig.legend(h, l, loc="upper center", ncol=len(l), fontsize=9, frameon=False)
            fig.tight_layout(rect=(0, 0, 1, 0.92)); fig.savefig(os.path.join(outdir, f"qps_vs_selectivity_{ds}_r{thr}.png"), dpi=150); plt.close(fig)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if not args:
        sys.exit(__doc__)
    d = args[0]
    thrs = [0.9, 0.95]
    if "--min-recalls" in sys.argv:
        thrs = [float(x) for x in sys.argv[sys.argv.index("--min-recalls") + 1].split(",")]
    if "--charts-only" in sys.argv:
        return charts(read_csv(os.path.join(d, "summary.csv")), thrs, d)
    rows = load(d)
    if not rows:
        sys.exit(f"no result JSONs in {d}")
    agg = aggregate(rows)
    meta = {}
    try:
        meta = json.load(open(os.path.join(d, "meta.json")))
    except (OSError, ValueError):
        pass
    write_csv(agg, os.path.join(d, "summary.csv"))
    write_md(agg, thrs, os.path.join(d, "summary.md"), meta)
    charts(agg, thrs, d)
    print(f"{len(rows)} points -> {len(agg)} configs; wrote summary.csv, summary.md in {d}")


if __name__ == "__main__":
    main()
