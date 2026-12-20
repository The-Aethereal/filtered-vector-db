"""Exact filtered ground truth for regimes x selectivities (see docs/data.md).

numpy only, memory bounded. Per chunk of queries (default 32) the distance block to ALL base
vectors (chunk x N float32 = 128 MB for sift1m) is computed once; every (regime, t) filter is
applied per query on the candidate id list. Distances from the matmul trick only pick candidates
(k + SLACK of them); the final top-k uses exact float64 distances, sorted by (distance, id).

Resumable: (regime, t) pairs whose files already exist are skipped (--force redoes), and the
partial results are checkpointed to gt/.partial.npz every --ckpt-every chunks.
"""
import argparse
import os
import time

import numpy as np

from vecs import parse_dataset, derived_dir, read_fvecs, read_ivecs, write_fvecs, write_ivecs
REPO_DATA = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "data")

SLACK = 50


def sqdist64(q, base, ids):
    """Exact squared L2 between q (d,) and base[ids] in float64."""
    diff = base[ids].astype(np.float64) - q.astype(np.float64)
    return (diff * diff).sum(-1)


def files_done(gt, regime, t):
    p = os.path.join(gt, f"{regime}_s{t}")
    need = [p + ".ivecs", p + ".fvecs", p + "_card.ivecs"]
    if regime != "indep":
        need.append(p + "_nclusters.ivecs")
    return all(os.path.exists(f) for f in need)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dataset", required=True)
    ap.add_argument("--data-dir", default=REPO_DATA)
    ap.add_argument("--queries", type=int, default=10000)
    ap.add_argument("--k", type=int, default=10)
    ap.add_argument("--regimes", default="indep,corr,anti")
    ap.add_argument("--t", default="1,10,100,500,1000")
    ap.add_argument("--chunk", type=int, default=32,
                    help="queries per chunk; distance block = chunk x N x 4 bytes")
    ap.add_argument("--ckpt-every", type=int, default=20, help="chunks between checkpoints")
    ap.add_argument("--force", action="store_true", help="recompute even if outputs exist")
    ap.add_argument("--check-official", action="store_true")
    a = ap.parse_args()

    t0 = time.time()
    regimes = a.regimes.split(",")
    ts = [int(v) for v in a.t.split(",")]
    n, _ = parse_dataset(a.dataset)
    out = derived_dir(a.data_dir, a.dataset)
    gt = os.path.join(out, "gt")
    all_keys = [(r, t) for r in regimes for t in ts]
    keys = [key for key in all_keys if a.force or not files_done(gt, *key)]
    print(f"{len(all_keys) - len(keys)} of {len(all_keys)} (regime,t) already done, {len(keys)} to compute")

    base = read_fvecs(os.path.join(a.data_dir, "sift", "sift_base.fvecs"), n)
    queries = read_fvecs(os.path.join(a.data_dir, "sift", "sift_query.fvecs"), a.queries)
    n, nq, k = base.shape[0], queries.shape[0], a.k

    if keys:
        run(a, keys, base, queries, out, gt, t0)

    if a.check_official:
        if ("indep", 1000) not in all_keys:
            print("--check-official needs indep with t=1000")
        else:
            p = os.path.join(gt, "indep_s1000")
            mine = read_fvecs(p + ".fvecs", nq)
            off = read_ivecs(os.path.join(a.data_dir, "sift", "sift_groundtruth.ivecs"), nq)[:, :k]
            good = 0
            for i in range(nq):
                od = sqdist64(queries[i], base, off[i])
                good += int(np.sum(od == mine[i].astype(np.float64)))
            print(f"official GT match rate (by distance): {good / (nq * k):.6f}")
    print(f"done in {time.time() - t0:.1f}s")


def run(a, keys, base, queries, out, gt, t0):
    n, nq, k = base.shape[0], queries.shape[0], a.k
    attrs = read_ivecs(os.path.join(out, "attrs.ivecs"))
    sel, cid = attrs[:, 0], attrs[:, 3].astype(np.int64)
    sizes = read_ivecs(os.path.join(out, "cluster_sizes.ivecs"))[:, 0].astype(np.int64)
    qclust = read_ivecs(os.path.join(out, "query_clusters.ivecs"), nq)
    nclust = len(sizes)
    print(f"N={n} Q={nq} k={k} chunk={a.chunk} (numpy, CPU) keys={keys}", flush=True)

    xnorm = (base * base).sum(1)
    kk = min(k + SLACK, n)
    # cluster members (ascending ids inside each cluster) for building candidate lists
    by_cluster = np.argsort(cid, kind="stable")
    cstart = np.r_[0, np.cumsum(sizes)]
    indep_ids = {t: np.flatnonzero(sel < t) for r, t in keys if r == "indep"}

    res_ids = {key: np.full((nq, k), -1, np.int32) for key in keys}
    res_d = {key: np.full((nq, k), np.inf, np.float32) for key in keys}
    res_card = {key: np.zeros((nq, 1), np.int32) for key in keys}
    res_ncl = {key: np.zeros((nq, 1), np.int32) for key in keys}

    ckpt = os.path.join(gt, ".partial.npz")
    meta = np.array([n, nq, k, a.chunk, len(keys)] + [hash_key(key) for key in keys])
    start = 0
    if os.path.exists(ckpt) and not a.force:
        z = np.load(ckpt)
        if np.array_equal(z["meta"], meta):
            start = int(z["done"])
            for j, key in enumerate(keys):
                res_ids[key], res_d[key] = z[f"ids{j}"], z[f"d{j}"]
                res_card[key], res_ncl[key] = z[f"card{j}"], z[f"ncl{j}"]
            print(f"resuming from checkpoint at query {start}")

    d = np.empty((a.chunk, n), np.float32)  # reused distance block
    nchunks = 0
    for s in range(start, nq, a.chunk):
        e = min(s + a.chunk, nq)
        q = queries[s:e]
        db = d[:e - s]
        np.matmul(q, base.T, out=db)
        db *= -2.0
        db += xnorm[None, :]
        db += (q * q).sum(1)[:, None]
        np.maximum(db, 0, out=db)  # computed once, reused for every filter
        qc = qclust[s:e].astype(np.int64)

        for key in keys:
            regime, t = key
            if regime != "indep":
                order = qc if regime == "corr" else qc[:, ::-1]  # nearest / farthest first
                cum = sizes[order].cumsum(1)
                nc = (cum * 1000 >= t * n).argmax(1) + 1  # total size >= t/1000 * N
                res_ncl[key][s:e, 0] = nc
                res_card[key][s:e, 0] = cum[np.arange(e - s), nc - 1]
            else:
                res_card[key][s:e, 0] = len(indep_ids[t])
            for i in range(e - s):
                if regime == "indep":
                    ids = indep_ids[t]
                else:
                    ids = np.concatenate([by_cluster[cstart[c]:cstart[c + 1]] for c in order[i, :nc[i]]])
                row = db[i]
                if len(ids) == n:  # every vector passes: no gather needed
                    sub, ids = row, None
                else:
                    sub = row[ids]
                if len(sub) > kk:
                    cand = np.argpartition(sub, kk - 1)[:kk]
                else:
                    cand = np.arange(len(sub))
                cand_ids = cand if ids is None else ids[cand]
                # exact float64 distances for candidates, then sort by (dist, id)
                dist = sqdist64(queries[s + i], base, cand_ids)
                o = np.lexsort((cand_ids, dist))[:k]
                res_ids[key][s + i, :len(o)] = cand_ids[o]
                res_d[key][s + i, :len(o)] = dist[o].astype(np.float32)
        nchunks += 1
        print(f"queries {e}/{nq}  ({time.time() - t0:.1f}s)", flush=True)
        if nchunks % a.ckpt_every == 0 and e < nq:
            save_ckpt(ckpt, meta, e, keys, res_ids, res_d, res_card, res_ncl)

    for regime, t in keys:
        p = os.path.join(gt, f"{regime}_s{t}")
        write_ivecs(p + ".ivecs", res_ids[(regime, t)])
        write_fvecs(p + ".fvecs", res_d[(regime, t)])
        write_ivecs(p + "_card.ivecs", res_card[(regime, t)])
        if regime != "indep":  # written last: files_done() sees the set complete only now
            write_ivecs(p + "_nclusters.ivecs", res_ncl[(regime, t)])
    if os.path.exists(ckpt):
        os.remove(ckpt)


def hash_key(key):
    return {"indep": 1, "corr": 2, "anti": 3}.get(key[0], 9) * 100000 + key[1]


def save_ckpt(ckpt, meta, done, keys, res_ids, res_d, res_card, res_ncl):
    arrs = {"meta": meta, "done": done}
    for j, key in enumerate(keys):
        arrs.update({f"ids{j}": res_ids[key], f"d{j}": res_d[key],
                     f"card{j}": res_card[key], f"ncl{j}": res_ncl[key]})
    os.makedirs(os.path.dirname(ckpt), exist_ok=True)
    np.savez(ckpt + ".tmp.npz", **arrs)
    os.replace(ckpt + ".tmp.npz", ckpt)


if __name__ == "__main__":
    main()
