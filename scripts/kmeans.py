"""Lloyd's k-means on a base prefix; also ranks all clusters for every query.

Writes into data/derived/<dataset>/: clusters.ivecs, centroids.fvecs,
cluster_sizes.ivecs, query_clusters.ivecs.

numpy only (BLAS matmul), memory bounded: the base (N x d float32, 512 MB for sift1m) is held
once; distance blocks are CHUNK x k floats (80 MB). Resumable: finished outputs are skipped
(--force redoes), and the centroids are checkpointed after every iteration in
.kmeans_ckpt.npz (deleted at the end), so a killed run continues at the last finished iteration.
"""
import argparse
import os
import time

import numpy as np

from vecs import parse_dataset, derived_dir, read_fvecs, write_fvecs, write_ivecs
REPO_DATA = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "data")

CHUNK = 20000  # points per distance block: 20000 x 1000 floats = 80 MB
QCHUNK = 1000  # queries per ranking block
OUTPUTS = ["clusters.ivecs", "centroids.fvecs", "cluster_sizes.ivecs", "query_clusters.ivecs"]


def assign(x, cent, cnorm, sums=None, cnt=None):
    """Nearest centroid id for every row of x (chunked). If sums/cnt are given, accumulate
    the per-cluster coordinate sums and counts in the same pass."""
    lab = np.empty(x.shape[0], dtype=np.int32)
    k = cent.shape[0]
    for s in range(0, x.shape[0], CHUNK):
        xb = x[s:s + CHUNK]
        d = xb @ cent.T
        d *= -2.0
        d += cnorm[None, :]  # ||x||^2 is constant per row, so it is left out
        lb = d.argmin(1).astype(np.int32)
        lab[s:s + CHUNK] = lb
        if sums is not None:
            o = np.argsort(lb, kind="stable")
            ls = lb[o]
            first = np.flatnonzero(np.r_[True, ls[1:] != ls[:-1]])
            ids = ls[first]
            sums[ids] += np.add.reduceat(xb[o], first, axis=0)
            cnt += np.bincount(lb, minlength=k)
    return lab


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dataset", required=True)
    ap.add_argument("--data-dir", default=REPO_DATA)
    ap.add_argument("--k", type=int, default=1000)
    ap.add_argument("--iters", type=int, default=20)
    ap.add_argument("--queries", type=int, default=10000)
    ap.add_argument("--seed", type=int, default=42)
    ap.add_argument("--force", action="store_true", help="recompute even if outputs exist")
    a = ap.parse_args()

    t0 = time.time()
    n, _ = parse_dataset(a.dataset)
    out = derived_dir(a.data_dir, a.dataset)
    ckpt = os.path.join(out, ".kmeans_ckpt.npz")
    if not a.force and all(os.path.exists(os.path.join(out, f)) for f in OUTPUTS):
        print(f"kmeans: outputs exist in {out}, skipping (--force to redo)")
        return
    base = read_fvecs(os.path.join(a.data_dir, "sift", "sift_base.fvecs"), n)
    queries = read_fvecs(os.path.join(a.data_dir, "sift", "sift_query.fvecs"), a.queries)
    n = base.shape[0]
    print(f"N={n} d={base.shape[1]} Q={queries.shape[0]} k={a.k} iters={a.iters} (numpy, CPU)")

    meta = np.array([n, a.k, a.seed, base.shape[1]])
    start = 0
    if os.path.exists(ckpt) and not a.force:
        z = np.load(ckpt)
        if np.array_equal(z["meta"], meta) and int(z["it"]) <= a.iters:
            cent, start = z["cent"], int(z["it"])
            print(f"resuming from checkpoint after iteration {start}")
    if start == 0:
        rng = np.random.default_rng(a.seed)
        cent = base[np.sort(rng.choice(n, a.k, replace=False))].copy()

    for it in range(start, a.iters):
        sums = np.zeros(cent.shape, np.float32)
        cnt = np.zeros(a.k, np.int64)
        assign(base, cent, (cent * cent).sum(1), sums, cnt)
        new = sums / np.maximum(cnt, 1)[:, None].astype(np.float32)
        empty = np.flatnonzero(cnt == 0)
        if len(empty) > 0:  # re-seed empty clusters from random base points
            rng = np.random.default_rng([a.seed, it])  # per-iteration, so resume is deterministic
            new[empty] = base[rng.choice(n, len(empty), replace=False)]
        cent = new.astype(np.float32)
        os.makedirs(out, exist_ok=True)
        np.savez(ckpt + ".tmp.npz", meta=meta, it=it + 1, cent=cent)
        os.replace(ckpt + ".tmp.npz", ckpt)
        print(f"iter {it + 1}/{a.iters}: {len(empty)} empty clusters re-seeded ({time.time() - t0:.1f}s)",
              flush=True)

    # final assignment with the final centroids, so clusters match centroids
    cnorm = (cent * cent).sum(1)
    lab = assign(base, cent, cnorm)
    sizes = np.bincount(lab, minlength=a.k).astype(np.int32)

    qc = np.empty((queries.shape[0], a.k), np.int32)
    for s in range(0, queries.shape[0], QCHUNK):
        q = queries[s:s + QCHUNK]
        d = (q * q).sum(1)[:, None] + cnorm[None, :] - 2.0 * (q @ cent.T)
        qc[s:s + QCHUNK] = np.argsort(d, axis=1, kind="stable")  # nearest first

    # query_clusters last: its presence implies the others were written
    write_ivecs(os.path.join(out, "clusters.ivecs"), lab.reshape(-1, 1))
    write_fvecs(os.path.join(out, "centroids.fvecs"), cent)
    write_ivecs(os.path.join(out, "cluster_sizes.ivecs"), sizes.reshape(-1, 1))
    write_ivecs(os.path.join(out, "query_clusters.ivecs"), qc)
    if os.path.exists(ckpt):
        os.remove(ckpt)
    print(f"wrote {out} (min/max cluster size {sizes.min()}/{sizes.max()}), total {time.time() - t0:.1f}s")


if __name__ == "__main__":
    main()
