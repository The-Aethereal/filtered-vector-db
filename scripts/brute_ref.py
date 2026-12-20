"""Brute-force reference QPS (unfiltered and filtered by mask) for the Day 16 comparison.

    python scripts/brute_ref.py --dataset sift100k --queries 1000 --out results/brute_sift100k.json
    python scripts/brute_ref.py --dataset sift1m --backend auto --selectivity 0.01,0.1,0.5

Backend: --backend auto uses torch+CUDA if importable and a GPU is visible (the cluster-only
"GPU brute-force reference"), else numpy on CPU. The JSON records which one ran. Throughput is
BATCHED (all queries, chunked), which is not comparable to per-query CPU latency; label it so.
The filtered case uses a random mask of the given selectivity (fixed seed), applied before top-k.
Needs numpy (torch optional); no other dependency.
"""
import argparse
import datetime
import json
import os
import platform
import resource
import socket
import subprocess
import time

import numpy as np

from vecs import parse_dataset, read_fvecs


def sh(cmd):
    try:
        return subprocess.run(cmd, shell=True, capture_output=True, text=True).stdout.strip()
    except OSError:
        return ""


def pick_backend(want):
    if want in ("auto", "torch"):
        try:
            import torch  # noqa: F401
            if torch.cuda.is_available():
                return "torch-cuda", torch
            if want == "torch":
                return "torch-cpu", torch
        except ImportError:
            if want == "torch":
                raise SystemExit("--backend torch requested but torch is not importable")
    return "numpy", None


def topk_numpy(base, bn, q, k, valid):
    """Top-k ids per query by squared L2 over base[valid] (valid=None -> all)."""
    d = bn[None, :] - 2 * (q @ base.T)
    if valid is not None:
        d[:, ~valid] = np.inf
    part = np.argpartition(d, k, axis=1)[:, :k]
    rows = np.arange(len(q))[:, None]
    order = np.argsort(d[rows, part], axis=1, kind="stable")
    return part[rows, order]


def run(backend, torch, base, queries, k, chunk, valid, reps):
    n = len(base)
    if backend == "numpy":
        bn = (base.astype(np.float64) ** 2).sum(1).astype(np.float32)
        fn = lambda q: topk_numpy(base, bn, q, k, valid)
    else:
        dev = "cuda" if backend == "torch-cuda" else "cpu"
        tb = torch.from_numpy(base).to(dev)
        tbn = (tb * tb).sum(1)
        tv = None if valid is None else torch.from_numpy(valid).to(dev)

        def fn(q):
            tq = torch.from_numpy(q).to(dev)
            d = tbn[None, :] - 2 * (tq @ tb.T)
            if tv is not None:
                d[:, ~tv] = float("inf")
            idx = torch.topk(d, k, dim=1, largest=False).indices
            return idx.cpu().numpy()
    fn(queries[:min(len(queries), chunk)])  # warm-up
    times, out = [], None
    for _ in range(reps):
        t0 = time.perf_counter()
        parts = [fn(queries[s:s + chunk]) for s in range(0, len(queries), chunk)]
        if backend == "torch-cuda":
            torch.cuda.synchronize()
        times.append(time.perf_counter() - t0)
        out = np.concatenate(parts)
    return out, times


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dataset", default="sift100k")
    ap.add_argument("--data-dir", default="data")
    ap.add_argument("--queries", type=int, default=1000)
    ap.add_argument("--k", type=int, default=10)
    ap.add_argument("--chunk", type=int, default=100, help="queries per batch (memory: chunk*N*4 B)")
    ap.add_argument("--reps", type=int, default=5)
    ap.add_argument("--selectivity", default="0.01,0.1,0.5", help="filtered runs; '' = none")
    ap.add_argument("--backend", default="auto", choices=["auto", "numpy", "torch"])
    ap.add_argument("--seed", type=int, default=7)
    ap.add_argument("--out", default="")
    a = ap.parse_args()

    n, _ = parse_dataset(a.dataset)
    sift = os.path.join(a.data_dir, "sift")
    base = read_fvecs(os.path.join(sift, "sift_base.fvecs"), n)
    queries = read_fvecs(os.path.join(sift, "sift_query.fvecs"), a.queries)
    backend, torch = pick_backend(a.backend)
    print(f"dataset={a.dataset} n={len(base)} queries={len(queries)} backend={backend}")

    results = []
    ref, times = run(backend, torch, base, queries, a.k, a.chunk, None, a.reps)
    med = float(np.median(times))
    results.append({"kind": "unfiltered", "selectivity": 1.0, "qps_median": len(queries) / med,
                    "qps_min": len(queries) / max(times), "qps_max": len(queries) / min(times),
                    "seconds": times})
    print(f"unfiltered qps(batched)={len(queries) / med:.0f}")
    rng = np.random.default_rng(a.seed)
    for s in [float(x) for x in a.selectivity.split(",") if x]:
        valid = rng.random(len(base)) < s
        if valid.sum() < a.k:
            print(f"selectivity {s}: fewer than k passing vectors, skipped")
            continue
        _, times = run(backend, torch, base, queries, a.k, a.chunk, valid, a.reps)
        med = float(np.median(times))
        results.append({"kind": "filtered", "selectivity": s, "passing": int(valid.sum()),
                        "qps_median": len(queries) / med, "qps_min": len(queries) / max(times),
                        "qps_max": len(queries) / min(times), "seconds": times})
        print(f"filtered s={s} (|S|={int(valid.sum())}) qps(batched)={len(queries) / med:.0f}")

    commit = sh("git rev-parse --short HEAD 2>/dev/null")
    date = datetime.date.today().isoformat()
    out = a.out or f"results/{date}_{commit or 'nogit'}_{a.dataset}_brute_{backend}.json"
    doc = {
        "run": {"tool": "brute_ref.py", "date": date, "commit": commit, "host": socket.gethostname(),
                "backend": backend, "numpy": np.__version__, "python": platform.python_version(),
                "cpu": platform.processor() or sh("grep -m1 'model name' /proc/cpuinfo"),
                "gpu": sh("nvidia-smi --query-gpu=name --format=csv,noheader 2>/dev/null"),
                "note": "batched throughput, not per-query latency"},
        "params": {"dataset": a.dataset, "n": int(len(base)), "dim": int(base.shape[1]),
                   "queries": len(queries), "k": a.k, "chunk": a.chunk, "reps": a.reps,
                   "seed": a.seed},
        "peak_rss_mib": round(resource.getrusage(resource.RUSAGE_SELF).ru_maxrss / 1024.0, 1),
        "points": results,
    }
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out, "w") as f:
        json.dump(doc, f, indent=1)
    print(f"wrote {out}")


if __name__ == "__main__":
    main()
