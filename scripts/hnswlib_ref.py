"""hnswlib reference run: same output table as tools/graph_diag, for comparing graph stats and recall.

    python scripts/hnswlib_ref.py --dataset sift100k --M 16 --efc 100 --ef 10,50,100,200 --queries 1000
    python scripts/hnswlib_ref.py --synthetic 20000 --dim 32      # Gaussian data, no files needed
    python scripts/hnswlib_ref.py --dataset sift1m --M 16 --efc 200 --save-index snaps/h1m.bin \
        --out results/hnswlib_sift1m.json                          # same JSON shape as graph_diag
    python scripts/hnswlib_ref.py --dataset sift1m --load-index snaps/h1m.bin   # skip the build

hnswlib is ONLY used here, never in the engine (VectorForge rule). Needs: pip install hnswlib numpy.
Built single-threaded (insert order = id order, like ours). hnswlib always uses the neighbour
heuristic (Alg. 4), so before our Day 5 its level-0 degree is expected to be LOWER than ours.
Degrees are read by parsing hnswlib's saved index file (it has no neighbour accessor).
"""
import argparse
import datetime
import json
import os
import resource
import socket
import struct
import subprocess
import tempfile
import time

import hnswlib
import numpy as np

from vecs import parse_dataset, read_fvecs


def parse_index(path, dim):
    """Return (entry, max_level, levels[n], degrees: list per level of np arrays)."""
    with open(path, "rb") as f:
        buf = f.read()
    # Header, as written by HierarchicalNSW::saveIndex (hnswalg.h).
    fmt = "<QQQQQQiIQQQdQ"
    (off0, max_el, n, size_per, label_off, off_data, max_level, entry, maxM, maxM0, M, _mult,
     _efc) = struct.unpack_from(fmt, buf, 0)
    pos = struct.calcsize(fmt)
    assert off0 == 0 and off_data == 4 + 4 * maxM0 and size_per == off_data + 4 * dim + 8
    level0 = np.frombuffer(buf, dtype=np.uint8, count=max_el * size_per, offset=pos)
    level0 = level0.reshape(max_el, size_per)[:n]
    deg0 = level0[:, :2].copy().view("<u2").ravel()  # count = low 16 bits of the first int
    pos += max_el * size_per
    per_level = 4 * (maxM + 1)
    levels = np.zeros(n, dtype=np.int32)
    upper = {}  # level -> list of degrees
    for i in range(n):
        (ll_size,) = struct.unpack_from("<I", buf, pos)
        pos += 4
        if ll_size:
            lv = ll_size // per_level
            levels[i] = lv
            for l in range(1, lv + 1):
                (cnt,) = struct.unpack_from("<H", buf, pos + (l - 1) * per_level)
                upper.setdefault(l, []).append(cnt)
            pos += ll_size
    degrees = [deg0] + [np.array(upper.get(l, []), dtype=np.int64) for l in range(1, max_level + 1)]
    return entry, max_level, levels, degrees, maxM, maxM0


def exact_knn(base, queries, k, chunk=100, extra=50):
    """Exact top-k by squared L2, ties by id: float32 matmul shortlist, float64 rerank."""
    bn = (base.astype(np.float64) ** 2).sum(1).astype(np.float32)
    out = np.empty((len(queries), k), dtype=np.int64)
    for s in range(0, len(queries), chunk):
        q = queries[s:s + chunk]
        d = bn[None, :] - 2 * (q @ base.T)  # per-query constant dropped (does not change order)
        cand = np.argpartition(d, k + extra, axis=1)[:, :k + extra]
        for j, row in enumerate(cand):
            exact = ((base[row].astype(np.float64) - q[j].astype(np.float64)) ** 2).sum(1)
            order = np.lexsort((row, exact))[:k]
            out[s + j] = row[order]
    return out


def sh(cmd):
    try:
        return subprocess.run(cmd, shell=True, capture_output=True, text=True).stdout.strip()
    except OSError:
        return ""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dataset", default="sift100k")
    ap.add_argument("--data-dir", default="data")
    ap.add_argument("--synthetic", type=int, default=0)
    ap.add_argument("--dim", type=int, default=32)
    ap.add_argument("--M", type=int, default=16)
    ap.add_argument("--efc", type=int, default=100)
    ap.add_argument("--ef", default="10,50,100,200")
    ap.add_argument("--queries", type=int, default=1000)
    ap.add_argument("--k", type=int, default=10)
    ap.add_argument("--save-index", default="", help="save the built hnswlib index here")
    ap.add_argument("--load-index", default="", help="load an index instead of building")
    ap.add_argument("--out", default="", help="results JSON (default results/<date>_hnswlib_<name>.json)")
    ap.add_argument("--no-json", action="store_true")
    a = ap.parse_args()

    if a.synthetic:
        rng = np.random.default_rng(11)
        base = rng.standard_normal((a.synthetic, a.dim), dtype=np.float32)
        queries = rng.standard_normal((a.queries, a.dim), dtype=np.float32)
        name = f"synthetic{a.synthetic}x{a.dim}"
    else:
        n, _ = parse_dataset(a.dataset)
        sift = os.path.join(a.data_dir, "sift")
        base = read_fvecs(os.path.join(sift, "sift_base.fvecs"), n)
        queries = read_fvecs(os.path.join(sift, "sift_query.fvecs"), a.queries)
        name = a.dataset
    n, dim = base.shape
    print(f"dataset={name} n={n} dim={dim} M={a.M} M0={2 * a.M} efC={a.efc} (hnswlib)")

    idx = hnswlib.Index(space="l2", dim=dim)
    if a.load_index:
        t0 = time.time()
        idx.load_index(a.load_index, max_elements=n)
        bs = None
        print(f"loaded {a.load_index}: {time.time() - t0:.2f} s (build time unknown)")
    else:
        idx.init_index(max_elements=n, M=a.M, ef_construction=a.efc, random_seed=42)
        idx.set_num_threads(1)
        t0 = time.time()
        idx.add_items(base, np.arange(n))
        bs = time.time() - t0
        print(f"build: {bs:.2f} s ({n / bs:.0f} inserts/s)")
    rss_mib = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss / 1024.0  # KiB on Linux
    print(f"peak RSS after build/load (recorded in JSON): {rss_mib:.0f} MiB")

    with tempfile.TemporaryDirectory() as td:
        path = a.save_index or os.path.join(td, "h.bin")
        if not a.load_index:
            idx.save_index(path)
        elif a.save_index:
            idx.save_index(path)
        else:
            path = a.load_index
        entry, top, levels, degrees, maxM, maxM0 = parse_index(path, dim)
    print(f"entry_point={entry} max_level={top}")
    print(f"{'level':<5} {'nodes':>10} {'share':>9} {'mean_deg':>9} {'min':>5} {'max':>5} {'cap':>7}")
    for l, d in enumerate(degrees):
        cap = maxM0 if l == 0 else maxM
        print(f"{l:<5} {len(d):>10} {len(d) / n:>9.5f} {d.mean():>9.2f} {d.min():>5} {d.max():>5} {cap:>7}")

    t0 = time.time()
    gt = exact_knn(base, queries, a.k)
    print(f"ground truth: {len(queries)} queries, {time.time() - t0:.2f} s")
    pts = []
    for ef in [int(x) for x in a.ef.split(",")]:
        idx.set_ef(max(ef, a.k))
        t0 = time.time()
        labels, _ = idx.knn_query(queries, k=a.k)
        s = time.time() - t0
        hit = sum(len(set(labels[i]) & set(gt[i])) for i in range(len(queries)))
        rec = hit / (len(queries) * a.k)
        pts.append({"ef": ef, "recall": round(rec, 6), "qps": round(len(queries) / s, 2),
                    "mean_dc": None})
        print(f"ef={ef:<5} recall@{a.k}={rec:.4f} qps={len(queries) / s:.0f}")

    if a.no_json:
        return
    commit = sh("git rev-parse --short HEAD 2>/dev/null")
    date = datetime.date.today().isoformat()
    out = a.out or f"results/{date}_{commit or 'nogit'}_{name}_hnswlib_M{a.M}_efc{a.efc}.json"
    doc = {
        "run": {"tool": "hnswlib_ref.py", "date": date, "commit": commit,
                "host": socket.gethostname(), "hnswlib": getattr(hnswlib, "__version__", ""),
                "numpy": np.__version__, "simd": "hnswlib-auto"},
        "params": {"dataset": name, "n": int(n), "dim": int(dim), "M": a.M, "M0": 2 * a.M,
                   "ef_construction": a.efc, "queries": len(queries), "k": a.k,
                   "selection": "heuristic", "threads": 1, "seed": 42},
        "build": {"seconds": None if bs is None else round(bs, 3),
                  "peak_rss_mib": round(rss_mib, 1)},
        "levels": [{"level": l, "nodes": int(len(d)), "mean_deg": round(float(d.mean()), 4),
                    "min": int(d.min()), "max": int(d.max())} for l, d in enumerate(degrees)],
        "points": pts,
    }
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out, "w") as f:
        json.dump(doc, f, indent=1)
    print(f"wrote {out}")


if __name__ == "__main__":
    main()
