"""Self-test on synthetic data (numpy only; no sentence-transformers, no download).
Run: python3 scripts/arxiv/test_arxiv_pipeline.py"""
import json
import os
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
sys.path.insert(0, HERE)
from vecs import write_fvecs, write_ivecs, read_ivecs  # noqa: E402
from embed import write_lookup  # noqa: E402
from gt import topk_exact  # noqa: E402


def main():
    with tempfile.TemporaryDirectory() as t:
        snap = os.path.join(t, "snap.json")
        with open(snap, "w") as f:
            for i in range(300):
                f.write(json.dumps({"id": f"{2001 + i % 20:02d}0{i % 9 + 1}.{i:05d}", "title": f"T{i}",
                                    "abstract": "x" * 250, "categories": "cs.LG math.ST" if i % 2 else "hep-th",
                                    "versions": [{"created": "Mon, 2 Feb 2015 10:00:00 GMT"}]}) + "\n")
        subprocess.check_call([sys.executable, "-I", os.path.join(HERE, "select_subset.py"), "--input", snap,
                               "--out", os.path.join(t, "o"), "--n", "100", "--queries", "10", "--archives", "cs"])
        lines = open(os.path.join(t, "o", "papers.jsonl")).read().splitlines()
        assert len(lines) == 110 and all(json.loads(l)["primary"] == "cs.LG" for l in lines)
        write_lookup(t, [{"title": "A\tB", "primary": "cs.LG", "year": 2021, "month": 3, "arxiv_id": "2103.1"}],
                     ["cs.LG", "math.ST"], ["cs", "math"])
        assert open(os.path.join(t, "ids.tsv")).read() == "0\tA B [cs.LG 2021-03, arXiv:2103.1]\n"
        assert open(os.path.join(t, "vocab.tsv")).read().splitlines() == [
            "category\tcs.LG\t0", "category\tmath.ST\t1", "cluster\tcs\t0", "cluster\tmath\t1"]
        rng = np.random.default_rng(0)
        base = rng.normal(size=(500, 16)).astype(np.float32)
        base /= np.linalg.norm(base, axis=1, keepdims=True)
        q = base[:5] + 0.01
        mask = np.arange(500) % 3 == 0
        ids, card = topk_exact(q, base, mask, 5, 2)
        full = base.astype(np.float64) @ q.astype(np.float64).T
        for i in range(5):
            exp = [j for j in np.argsort(-full[:, i], kind="stable") if mask[j]][:5]
            assert list(ids[i]) == exp, (ids[i], exp)
        assert card == mask.sum()
        write_ivecs(os.path.join(t, "x.ivecs"), ids)
        assert (read_ivecs(os.path.join(t, "x.ivecs")) == ids).all()
    print("ok")


if __name__ == "__main__":
    main()
