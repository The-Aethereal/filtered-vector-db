"""Lloyd's k-means on a base prefix; also ranks all clusters for every query.

Writes into data/derived/<dataset>/: clusters.ivecs, centroids.fvecs,
cluster_sizes.ivecs, query_clusters.ivecs.
"""
import argparse
import os
import time

import numpy as np
import torch

from vecs import parse_dataset, derived_dir, read_fvecs, write_fvecs, write_ivecs
REPO_DATA = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "data")

CHUNK = 20000  # points per distance block: 20000 x 1000 floats = 80 MB


def assign(x, cent, cnorm):
    """Nearest centroid id for every row of x (chunked)."""
    out = torch.empty(x.shape[0], dtype=torch.int64, device=x.device)
    for s in range(0, x.shape[0], CHUNK):
        xb = x[s:s + CHUNK]
        d = cnorm[None, :] - 2.0 * (xb @ cent.T)  # ||x||^2 is constant per row
        out[s:s + CHUNK] = d.argmin(1)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dataset", required=True)
    ap.add_argument("--data-dir", default=REPO_DATA)
    ap.add_argument("--k", type=int, default=1000)
    ap.add_argument("--iters", type=int, default=20)
    ap.add_argument("--queries", type=int, default=10000)
    ap.add_argument("--seed", type=int, default=42)
    a = ap.parse_args()

    t0 = time.time()
    n, _ = parse_dataset(a.dataset)
    base = read_fvecs(os.path.join(a.data_dir, "sift", "sift_base.fvecs"), n)
    queries = read_fvecs(os.path.join(a.data_dir, "sift", "sift_query.fvecs"), a.queries)
    n = base.shape[0]
    dev = "cuda" if torch.cuda.is_available() else "cpu"
    print(f"N={n} d={base.shape[1]} Q={queries.shape[0]} k={a.k} device={dev}")

    rng = np.random.default_rng(a.seed)
    x = torch.from_numpy(base).to(dev)
    cent = x[torch.from_numpy(rng.choice(n, a.k, replace=False)).to(dev)].clone()

    for it in range(a.iters):
        cnorm = (cent * cent).sum(1)
        lab = assign(x, cent, cnorm)
        sums = torch.zeros_like(cent)
        sums.index_add_(0, lab, x)
        cnt = torch.bincount(lab, minlength=a.k)
        new = sums / cnt.clamp(min=1)[:, None].float()
        empty = (cnt == 0).nonzero().flatten()
        if len(empty) > 0:  # re-seed empty clusters from random base points
            pick = torch.from_numpy(rng.choice(n, len(empty), replace=False)).to(dev)
            new[empty] = x[pick]
        cent = new
        print(f"iter {it + 1}/{a.iters}: {len(empty)} empty clusters re-seeded ({time.time() - t0:.1f}s)")

    # final assignment with the final centroids, so clusters match centroids
    lab = assign(x, cent, (cent * cent).sum(1))
    sizes = torch.bincount(lab, minlength=a.k)

    q = torch.from_numpy(queries).to(dev)
    d = (q * q).sum(1)[:, None] + (cent * cent).sum(1)[None, :] - 2.0 * (q @ cent.T)
    qc = d.argsort(dim=1, stable=True)  # nearest first

    out = derived_dir(a.data_dir, a.dataset)
    write_ivecs(os.path.join(out, "clusters.ivecs"), lab.cpu().numpy().reshape(-1, 1))
    write_fvecs(os.path.join(out, "centroids.fvecs"), cent.cpu().numpy())
    write_ivecs(os.path.join(out, "cluster_sizes.ivecs"), sizes.cpu().numpy().reshape(-1, 1))
    write_ivecs(os.path.join(out, "query_clusters.ivecs"), qc.cpu().numpy())
    print(f"wrote {out} (min/max cluster size {sizes.min().item()}/{sizes.max().item()}), total {time.time() - t0:.1f}s")


if __name__ == "__main__":
    main()
