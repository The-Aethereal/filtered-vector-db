"""Makes web/sample/ from a directory written by scripts/arxiv/{select_subset,embed}.py.

    python -m web.make_sample ~/data/arxiv/d100k

Takes the same number of papers from each topic below (reproducible: --seed), so that every topic in
the sample has enough papers to be useful. Vectors are stored as 8-bit numbers: a quarter of the
size, and cosine distance does not depend on the scale. Not needed to run the site."""
import argparse
import gzip
import json
import os
import random

import numpy as np

TOPICS = ["cs.LG", "cs.CL", "cs.CV", "cs.AI", "cs.RO", "cs.CR", "cs.HC", "cs.SE", "cs.IR", "cs.DB", "cs.SD",
          "eess.SP", "math.CO", "math.NT", "math.OC", "math.PR", "physics.optics", "physics.flu-dyn",
          "physics.ao-ph", "physics.med-ph", "physics.soc-ph", "q-bio.NC", "q-bio.PE", "stat.ME"]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("source")
    ap.add_argument("--per-topic", type=int, default=420)
    ap.add_argument("--min-year", type=int, default=2010)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--out", default=os.path.join(os.path.dirname(__file__), "sample"))
    a = ap.parse_args()
    base = np.memmap(os.path.join(a.source, "base.fvecs"), dtype=np.float32, mode="r")
    dim = int(base[:1].view(np.int32)[0])
    base = base.reshape(-1, dim + 1)[:, 1:]
    by_topic = {t: [] for t in TOPICS}
    with open(os.path.join(a.source, "papers.jsonl"), encoding="utf-8") as f:
        for row, line in zip(range(len(base)), f):
            p = json.loads(line)
            if p["primary"] in by_topic and p["year"] >= a.min_year:
                by_topic[p["primary"]].append((row, p))
    rng = random.Random(a.seed)
    chosen = []
    for papers in by_topic.values():
        chosen += rng.sample(papers, min(a.per_topic, len(papers)))
    chosen.sort(key=lambda x: x[0])
    v = np.asarray(base[[row for row, _ in chosen]])
    small = np.rint(v / np.abs(v).max(axis=1, keepdims=True) * 127).astype(np.int8)
    os.makedirs(a.out, exist_ok=True)
    text = "".join(json.dumps(p, ensure_ascii=False) + "\n" for _, p in chosen).encode()
    for name, data in (("papers.jsonl.gz", text), ("vectors.i8.gz", small.tobytes())):
        with open(os.path.join(a.out, name), "wb") as f:
            f.write(gzip.compress(data, 9, mtime=0))
    print("%d papers, %d topics, dim %d" % (len(chosen), len(by_topic), dim),
          {t: len(p) for t, p in by_topic.items() if len(p) < a.per_topic} or "")


if __name__ == "__main__":
    main()
