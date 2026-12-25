"""Step 0 (mirror only): arXiv metadata parquet shards -> the JSON Lines file select_subset.py reads.

The Hugging Face dataset librarian-bots/arxiv-metadata-snapshot (CC0, no login) mirrors the Kaggle
snapshot as parquet. Only the columns the pipeline needs are kept. Needs pyarrow.
  python3 scripts/arxiv/parquet_to_jsonl.py --out data/arxiv/raw/arxiv.jsonl data/arxiv/raw/*.parquet
"""
import argparse
import json

import pyarrow.parquet as pq

COLUMNS = ["id", "title", "abstract", "categories", "versions"]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("shards", nargs="+")
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    n = 0
    with open(a.out, "w", encoding="utf-8") as f:
        for path in sorted(a.shards):
            for batch in pq.ParquetFile(path).iter_batches(batch_size=20000, columns=COLUMNS):
                for r in batch.to_pylist():
                    f.write(json.dumps(r, ensure_ascii=False) + "\n")
                    n += 1
    print(f"wrote {n} records to {a.out}")


if __name__ == "__main__":
    main()
