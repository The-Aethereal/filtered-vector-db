"""hnswlib reference run: same output table as tools/graph_diag, for comparing graph stats and recall.

    python scripts/hnswlib_ref.py --dataset sift100k --M 16 --efc 100 --ef 10,50,100,200 --queries 1000
    python scripts/hnswlib_ref.py --synthetic 20000 --dim 32      # Gaussian data, no files needed

hnswlib is ONLY used here, never in the engine (VectorForge rule). Needs: pip install hnswlib numpy.
Built single-threaded (insert order = id order, like ours). hnswlib always uses the neighbour
heuristic (Alg. 4), so before our Day 5 its level-0 degree is expected to be LOWER than ours.
Degrees are read by parsing hnswlib's saved index file (it has no neighbour accessor).
"""
import argparse
import os
import struct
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


def exact_knn(base, queries, k, chunk=200):
    """Exact top-k by squared L2 (float64), ties by id."""
    bn = (base.astype(np.float64) ** 2).sum(1)
    out = np.empty((len(queries), k), dtype=np.int64)
    for s in range(0, len(queries), chunk):
        q = queries[s:s + chunk].astype(np.float64)
        d = (q ** 2).sum(1)[:, None] - 2 * q @ base.T.astype(np.float64) + bn[None, :]
        cand = np.argpartition(d, k + 20, axis=1)[:, :k + 20]
        for j, row in enumerate(cand):
            exact = ((base[row].astype(np.float64) - q[j]) ** 2).sum(1)
            order = np.lexsort((row, exact))[:k]
            out[s + j] = row[order]
    return out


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
    idx.init_index(max_elements=n, M=a.M, ef_construction=a.efc, random_seed=42)
    idx.set_num_threads(1)
    t0 = time.time()
    idx.add_items(base, np.arange(n))
    bs = time.time() - t0
    print(f"build: {bs:.2f} s ({n / bs:.0f} inserts/s)")

    with tempfile.TemporaryDirectory() as td:
        path = os.path.join(td, "h.bin")
        idx.save_index(path)
        entry, top, levels, degrees, maxM, maxM0 = parse_index(path, dim)
    print(f"entry_point={entry} max_level={top}")
    print(f"{'level':<5} {'nodes':>10} {'share':>9} {'mean_deg':>9} {'min':>5} {'max':>5} {'cap':>7}")
    for l, d in enumerate(degrees):
        cap = maxM0 if l == 0 else maxM
        print(f"{l:<5} {len(d):>10} {len(d) / n:>9.5f} {d.mean():>9.2f} {d.min():>5} {d.max():>5} {cap:>7}")

    t0 = time.time()
    gt = exact_knn(base, queries, a.k)
    print(f"ground truth: {len(queries)} queries, {time.time() - t0:.2f} s")
    for ef in [int(x) for x in a.ef.split(",")]:
        idx.set_ef(max(ef, a.k))
        t0 = time.time()
        labels, _ = idx.knn_query(queries, k=a.k)
        s = time.time() - t0
        hit = sum(len(set(labels[i]) & set(gt[i])) for i in range(len(queries)))
        print(f"ef={ef:<5} recall@{a.k}={hit / (len(queries) * a.k):.4f} qps={len(queries) / s:.0f}")


if __name__ == "__main__":
    main()
