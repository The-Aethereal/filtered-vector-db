"""Self-test of the data scripts on synthetic data. Run: python3 scripts/test_data_scripts.py"""
import os
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from vecs import read_fvecs, read_ivecs, write_fvecs, write_ivecs  # noqa: E402

N, D, NQ, K, KMEANS_K, CHECKQ = 5000, 16, 50, 10, 20, 20
REGIMES, TS = ["indep", "corr", "anti"], [1, 10, 100, 500, 1000]


def run(script, *args):
    r = subprocess.run([sys.executable, os.path.join(HERE, script), *args],
                       capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout, r.stderr)
        raise SystemExit(f"{script} failed")
    return r.stdout


def main():
    with tempfile.TemporaryDirectory() as tmp:
        rng = np.random.default_rng(1)
        os.makedirs(f"{tmp}/sift")
        base = rng.integers(0, 101, (N, D)).astype(np.float32)
        qry = rng.integers(0, 101, (NQ, D)).astype(np.float32)
        write_fvecs(f"{tmp}/sift/sift_base.fvecs", base)
        write_fvecs(f"{tmp}/sift/sift_query.fvecs", qry)

        # vecs round trip
        assert np.array_equal(read_fvecs(f"{tmp}/sift/sift_base.fvecs", 100), base[:100])
        write_ivecs(f"{tmp}/x.ivecs", np.arange(6, dtype=np.int32).reshape(2, 3))
        assert read_ivecs(f"{tmp}/x.ivecs").tolist() == [[0, 1, 2], [3, 4, 5]]

        ds = f"custom:{N}"
        run("kmeans.py", "--dataset", ds, "--data-dir", tmp, "--k", str(KMEANS_K),
            "--iters", "5", "--queries", str(NQ))
        run("gen_attrs.py", "--dataset", ds, "--data-dir", tmp)
        out = run("ground_truth.py", "--dataset", ds, "--data-dir", tmp, "--queries", str(NQ),
                  "--chunk", "16")
        print(out.strip().splitlines()[-1])
        # resumability: a second run must skip everything and leave the files untouched
        gtf = f"{tmp}/derived/custom{N}/gt/anti_s100.ivecs"
        m0 = os.path.getmtime(gtf)
        assert "skipping" in run("kmeans.py", "--dataset", ds, "--data-dir", tmp, "--k", str(KMEANS_K))
        assert "15 of 15 (regime,t) already done" in run(
            "ground_truth.py", "--dataset", ds, "--data-dir", tmp, "--queries", str(NQ))
        assert os.path.getmtime(gtf) == m0

        der = f"{tmp}/derived/custom{N}"
        attrs = read_ivecs(f"{der}/attrs.ivecs")
        sizes = read_ivecs(f"{der}/cluster_sizes.ivecs")[:, 0]
        qc = read_ivecs(f"{der}/query_clusters.ivecs")
        cl = read_ivecs(f"{der}/clusters.ivecs")[:, 0]
        assert attrs.shape == (N, 4) and np.array_equal(attrs[:, 3], cl)
        assert np.all(np.bincount(attrs[:, 0], minlength=1000) == N // 1000)
        assert attrs[:, 1].max() < 100 and attrs[:, 2].max() < 365
        assert np.array_equal(np.bincount(cl, minlength=KMEANS_K), sizes)
        assert all(sorted(r) == list(range(KMEANS_K)) for r in qc)
        cent = read_fvecs(f"{der}/centroids.fvecs")
        for i in range(NQ):  # query_clusters nearest first
            dc = ((cent.astype(np.float64) - qry[i]) ** 2).sum(1)
            assert np.all(np.diff(dc[qc[i]]) >= -1e-6)

        for regime in REGIMES:
            for t in TS:
                p = f"{der}/gt/{regime}_s{t}"
                ids, dist = read_ivecs(p + ".ivecs"), read_fvecs(p + ".fvecs")
                card = read_ivecs(p + "_card.ivecs")[:, 0]
                ncl = read_ivecs(p + "_nclusters.ivecs")[:, 0] if regime != "indep" else None
                for i in range(CHECKQ):
                    # naive independent reference
                    if regime == "indep":
                        passing = attrs[:, 0] < t
                    else:
                        order = qc[i] if regime == "corr" else qc[i][::-1]
                        used, tot = [], 0
                        for c in order:
                            used.append(c)
                            tot += sizes[c]
                            if tot * 1000 >= t * N:
                                break
                        assert ncl[i] == len(used), (regime, t, i)
                        passing = np.isin(cl, used)
                    assert card[i] == passing.sum()
                    if regime == "indep":
                        assert card[i] == t * N // 1000
                    else:
                        assert card[i] * 1000 >= t * N
                    if regime != "indep":
                        assert card[i] == sizes[used].sum()
                    d = ((base.astype(np.float64) - qry[i].astype(np.float64)) ** 2).sum(1)
                    d[~passing] = np.inf
                    o = np.lexsort((np.arange(N), d))[:K]
                    want = np.where(np.isfinite(d[o]), d[o], np.inf)
                    assert np.array_equal(dist[i].astype(np.float64), want), (regime, t, i)
                    wid = np.where(np.isfinite(d[o]), o, -1)
                    assert np.array_equal(ids[i], wid), (regime, t, i)
        print("all checks passed: vecs round trip, kmeans/attrs invariants, GT == naive "
              f"for {CHECKQ} queries x {len(REGIMES) * len(TS)} (regime,t)")


if __name__ == "__main__":
    main()
