"""Exact filtered ground truth for regimes x selectivities (see docs/data.md).

For each chunk of queries the distance matrix to ALL base vectors is computed once;
every (regime, t) mask is applied to it. Distances from the matmul trick are only used
to pick candidates (k + SLACK of them); the final top-k uses exact float64 distances,
sorted by (distance, id).
"""
import argparse
import os
import time

import numpy as np
import torch

from vecs import parse_dataset, derived_dir, read_fvecs, read_ivecs, write_fvecs, write_ivecs
REPO_DATA = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "data")

SLACK = 50


def sqdist64(q, base, ids):
    """Exact squared L2 between q (d,) and base[ids] in float64."""
    diff = base[ids].astype(np.float64) - q.astype(np.float64)
    return (diff * diff).sum(-1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dataset", required=True)
    ap.add_argument("--data-dir", default=REPO_DATA)
    ap.add_argument("--queries", type=int, default=10000)
    ap.add_argument("--k", type=int, default=10)
    ap.add_argument("--regimes", default="indep,corr,anti")
    ap.add_argument("--t", default="1,10,100,500,1000")
    ap.add_argument("--chunk", type=int, default=100, help="queries per chunk")
    ap.add_argument("--check-official", action="store_true")
    a = ap.parse_args()

    t0 = time.time()
    regimes = a.regimes.split(",")
    ts = [int(v) for v in a.t.split(",")]
    n, _ = parse_dataset(a.dataset)
    out = derived_dir(a.data_dir, a.dataset)
    base = read_fvecs(os.path.join(a.data_dir, "sift", "sift_base.fvecs"), n)
    queries = read_fvecs(os.path.join(a.data_dir, "sift", "sift_query.fvecs"), a.queries)
    n, nq, k = base.shape[0], queries.shape[0], a.k
    attrs = read_ivecs(os.path.join(out, "attrs.ivecs"))
    sel, cluster_id = attrs[:, 0], attrs[:, 3]
    sizes = read_ivecs(os.path.join(out, "cluster_sizes.ivecs"))[:, 0]
    qclust = read_ivecs(os.path.join(out, "query_clusters.ivecs"), nq)
    nclust = len(sizes)

    dev = "cuda" if torch.cuda.is_available() else "cpu"
    print(f"N={n} Q={nq} k={k} device={dev} regimes={regimes} t={ts}")
    xb = torch.from_numpy(base).to(dev)
    xnorm = (xb * xb).sum(1)
    cid = torch.from_numpy(cluster_id.astype(np.int64)).to(dev)
    sel_t = torch.from_numpy(sel.astype(np.int64)).to(dev)
    sizes_t = torch.from_numpy(sizes.astype(np.int64)).to(dev)
    kk = min(k + SLACK, n)

    keys = [(r, t) for r in regimes for t in ts]
    res_ids = {key: np.full((nq, k), -1, np.int32) for key in keys}
    res_d = {key: np.full((nq, k), np.inf, np.float32) for key in keys}
    res_card = {key: np.zeros((nq, 1), np.int32) for key in keys}
    res_ncl = {key: np.zeros((nq, 1), np.int32) for key in keys}

    for s in range(0, nq, a.chunk):
        e = min(s + a.chunk, nq)
        q = torch.from_numpy(queries[s:e]).to(dev)
        d = (q * q).sum(1)[:, None] + xnorm[None, :] - 2.0 * (q @ xb.T)
        d.clamp_(min=0)  # computed once, reused for every mask
        qc = torch.from_numpy(qclust[s:e].astype(np.int64)).to(dev)

        for regime, t in keys:
            if regime == "indep":
                mask = (sel_t < t)[None, :].expand(e - s, n)
                card = np.full(e - s, int(mask[0].sum()))
            else:
                order = qc if regime == "corr" else qc.flip(1)  # nearest / farthest first
                cum = sizes_t[order].cumsum(1)
                enough = cum * 1000 >= t * n  # total size >= t/1000 * N
                nc = enough.int().argmax(1) + 1
                allowed = torch.zeros(e - s, nclust, dtype=torch.bool, device=dev)
                allowed.scatter_(1, order, torch.arange(nclust, device=dev)[None, :] < nc[:, None])
                mask = allowed[:, cid]
                card = cum.gather(1, (nc - 1)[:, None])[:, 0].cpu().numpy()
                res_ncl[(regime, t)][s:e, 0] = nc.cpu().numpy()
            masked = d.masked_fill(~mask, float("inf"))
            cand = masked.topk(kk, dim=1, largest=False).indices.cpu().numpy()
            res_card[(regime, t)][s:e, 0] = card

            # exact float64 distances for candidates, then sort by (dist, id)
            dist = np.empty(cand.shape, np.float64)
            for i in range(e - s):
                dist[i] = sqdist64(queries[s + i], base, cand[i])
            ok = np.take_along_axis(mask.cpu().numpy(), cand, axis=1)
            dist[~ok] = np.inf
            o = np.lexsort((cand, dist), axis=-1)[:, :k]
            ids = np.take_along_axis(cand, o, 1)
            dd = np.take_along_axis(dist, o, 1)
            ids[~np.isfinite(dd)] = -1
            res_ids[(regime, t)][s:e, :ids.shape[1]] = ids
            res_d[(regime, t)][s:e, :ids.shape[1]] = dd.astype(np.float32)
        print(f"queries {e}/{nq}  ({time.time() - t0:.1f}s)")

    gt = os.path.join(out, "gt")
    for regime, t in keys:
        p = os.path.join(gt, f"{regime}_s{t}")
        write_ivecs(p + ".ivecs", res_ids[(regime, t)])
        write_fvecs(p + ".fvecs", res_d[(regime, t)])
        write_ivecs(p + "_card.ivecs", res_card[(regime, t)])
        if regime != "indep":
            write_ivecs(p + "_nclusters.ivecs", res_ncl[(regime, t)])

    if a.check_official:
        if ("indep", 1000) not in res_ids:
            print("--check-official needs indep with t=1000")
        else:
            off = read_ivecs(os.path.join(a.data_dir, "sift", "sift_groundtruth.ivecs"), nq)[:, :k]
            ids = res_ids[("indep", 1000)]
            good = 0
            for i in range(nq):
                od = sqdist64(queries[i], base, off[i])
                good += int(np.sum(od == res_d[("indep", 1000)][i].astype(np.float64)))
            print(f"official GT match rate (by distance): {good / (nq * k):.6f}")
    print(f"done in {time.time() - t0:.1f}s")


if __name__ == "__main__":
    main()
