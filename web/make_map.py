"""Makes static/map.json, the map on the first screen: 1,100 real papers from the sample, placed so that
papers about similar things are close (t-SNE on the search vectors). Not needed to run the site.

    python -m web.make_map"""
import json
import os

import numpy as np

from .build import plain, read_sample

GROUPS = ["AI", "Computing", "Mathematics", "Physics", "Life sciences"]
AI = {"cs.LG", "cs.CL", "cs.CV", "cs.AI", "cs.RO", "cs.NE", "stat.ML"}


def group(code):
    if code in AI:
        return 0
    return {"cs": 1, "eess": 1, "math": 2, "stat": 2, "physics": 3, "q-bio": 4}[code.split(".")[0]]


def tsne(x, perplexity=30, steps=700, seed=3):
    """Exact t-SNE (van der Maaten and Hinton, 2008); fine for a thousand points."""
    n = len(x)
    d = np.maximum(2 - 2 * x @ x.T, 0)
    p = np.zeros((n, n))
    for i in range(n):  # find the width that gives each point the wanted number of neighbours
        lo, hi, beta = 0.0, np.inf, 1.0
        for _ in range(50):
            row = np.exp(-(d[i] - np.partition(d[i], 1)[1]) * beta)
            row[i] = 0
            row /= row.sum()
            entropy = -(row[row > 0] * np.log(row[row > 0])).sum()
            if abs(entropy - np.log(perplexity)) < 1e-4:
                break
            lo, hi = (beta, hi) if entropy > np.log(perplexity) else (lo, beta)
            beta = beta * 2 if hi == np.inf else (lo + hi) / 2
        p[i] = row
    p = np.maximum((p + p.T) / (2 * n), 1e-12)
    y = np.random.default_rng(seed).normal(scale=1e-4, size=(n, 2))
    speed = np.zeros_like(y)
    for step in range(steps):
        diff = y[:, None] - y[None]
        q = 1 / (1 + (diff ** 2).sum(-1))
        np.fill_diagonal(q, 0)
        pull = (p * (12 if step < 200 else 1) - q / q.sum()) * q
        speed = (0.5 if step < 200 else 0.8) * speed - 200 * 4 * (pull[:, :, None] * diff).sum(1)
        y += speed
        y -= y.mean(0)
    return y


def main():
    rows = [(p, v) for i, (p, v) in enumerate(read_sample()) if i % 9 == 0]
    x = np.array([v for _, v in rows], dtype=np.float64)
    x /= np.linalg.norm(x, axis=1, keepdims=True)
    y = tsne(x)
    lo, hi = np.percentile(y, [0.5, 99.5], axis=0)
    y = np.clip((y - lo) / (hi - lo), 0, 1)
    out = {"groups": GROUPS, "papers": [[p["arxiv_id"], round(float(a), 3), round(float(b), 3), group(p["primary"]),
                                          plain(p["title"])] for (p, _), (a, b) in zip(rows, y)]}
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "static", "map.json")
    with open(path, "w", encoding="utf-8") as f:
        json.dump(out, f, ensure_ascii=False, separators=(",", ":"))
    print(len(rows), "papers,", os.path.getsize(path), "bytes")


if __name__ == "__main__":
    main()
