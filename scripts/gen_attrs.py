"""Synthetic attributes: attrs.ivecs (N x 4: sel, category, day, cluster_id). See docs/data.md."""
import argparse
import os

import numpy as np

from vecs import parse_dataset, derived_dir, read_ivecs, write_ivecs
REPO_DATA = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "data")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dataset", required=True)
    ap.add_argument("--data-dir", default=REPO_DATA)
    a = ap.parse_args()

    n, _ = parse_dataset(a.dataset)
    out = derived_dir(a.data_dir, a.dataset)
    cluster_id = read_ivecs(os.path.join(out, "clusters.ivecs"))[:, 0]
    if len(cluster_id) != n:
        raise SystemExit(f"clusters.ivecs has {len(cluster_id)} rows, expected {n}")

    rng = np.random.default_rng(42)
    perm = rng.permutation(n)
    sel = perm * 1000 // n
    w = 1.0 / (np.arange(100) + 1.0) ** 1.1
    category = rng.choice(100, size=n, p=w / w.sum())
    day = rng.integers(0, 365, n)

    attrs = np.stack([sel, category, day, cluster_id], axis=1).astype(np.int32)
    write_ivecs(os.path.join(out, "attrs.ivecs"), attrs)
    print(f"wrote {os.path.join(out, 'attrs.ivecs')} shape {attrs.shape}")


if __name__ == "__main__":
    main()
