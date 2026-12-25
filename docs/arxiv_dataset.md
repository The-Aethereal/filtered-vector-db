# arXiv embedding dataset (Day 17 part B, demo data for Day 18)

Vectors from paper titles + abstracts with a pretrained sentence-embedding model (allowed by VectorForge;
the model only produces vectors and is not part of the engine). Scripts: `scripts/arxiv/`.

## Steps (run from the repo root)

1. **Download.** Two sources with the same records (CC0). Put them outside git, e.g. `data/arxiv/raw/`.
   - No login: the Hugging Face mirror
     [librarian-bots/arxiv-metadata-snapshot](https://huggingface.co/datasets/librarian-bots/arxiv-metadata-snapshot)
     (11 parquet shards, 2.7 GB). Convert it with `pip install pyarrow` and
     `python3 scripts/arxiv/parquet_to_jsonl.py --out data/arxiv/raw/arxiv.jsonl data/arxiv/raw/*.parquet`.
   - Kaggle login: [Cornell-University/arxiv](https://www.kaggle.com/datasets/Cornell-University/arxiv), file
     `arxiv-metadata-oai-snapshot.json` (JSON Lines, ~4 GB).
2. **Select** (stdlib only):
   `python3 scripts/arxiv/select_subset.py --input data/arxiv/raw/arxiv.jsonl --out data/arxiv/d100k --n 100000 --queries 1000 --archives cs,math,stat,physics,q-bio,eess`
   Deterministic reservoir sample (`--seed`) of papers with a year, a title and an abstract of at least 200 chars.
   `--archives` filters on the primary category's archive (text before the dot); empty keeps everything.
   Queries are held-out papers: never in the base set.
3. **Embed** (optional dependency; a GPU is faster but not needed):
   `pip install sentence-transformers` then
   `python3 scripts/arxiv/embed.py --dir data/arxiv/d100k` (default model `all-MiniLM-L6-v2`, D=384; `--model` to change).
   Without the package the script prints this message and exits with code 2. Text = `title + ". " + abstract`.
   Vectors are L2-normalised, so cosine similarity = inner product. 100k papers: minutes on a GPU, ~1 h on a laptop CPU.
4. **Ground truth** (numpy only): `python3 scripts/arxiv/gt.py --dir data/arxiv/d100k --k 10`
5. Self-test (synthetic, no downloads): `python3 scripts/arxiv/test_arxiv_pipeline.py`

## Output files (in `--dir`; formats as in docs/data.md: little-endian `.fvecs` float32 / `.ivecs` int32)

| File | Shape | Content |
|---|---|---|
| `base.fvecs` | N x D | normalised embeddings; row number = vector id |
| `query.fvecs` | Q x D | normalised embeddings of held-out papers |
| `attrs.ivecs` | N x 4 | 0 `category_id` (primary category, e.g. cs.LG), 1 `year` (first version), 2 `month` (1-12), 3 `cluster_id` (archive of the primary category: cs, math, ...) |
| `query_attrs.ivecs` | Q x 4 | same layout for the queries |
| `meta.tsv` | N rows | header `id arxiv_id primary year month title`, tab separated; `id` = base row; look results up here |
| `query_meta.tsv` | Q rows | same for queries |
| `ids.tsv`, `vocab.tsv` | | what `paper_search` reads: display titles, and names for filter values (`category=cs.LG`) |
| `categories.json` | | `categories[i]` = name of category_id i, `clusters[i]` = name of cluster_id i, and the model name |
| `papers.jsonl`, `selection.json` | | intermediate (full text, selection parameters) |
| `gt/<filter>.ivecs` | Q x 10 | exact top-10 base ids by cosine, best first, `-1` pads |
| `gt/<filter>_card.ivecs` | Q x 1 | number of base rows passing the filter |
| `gt/filters.tsv` | | `<filter>` name and its `paper_search` filter text, for `--eval` |

Filters in `gt/`: `all`; `cat<id>` for the 5 most frequent categories; `year2000`, `year2015`, `year2022`
(year >= Y); `cat<top1>_year2022` (combined). Change with `--top-cats`, `--years`.
`gt.py` follows `scripts/ground_truth.py`: float32 matmul picks k+50 candidates, final order by exact float64
score, ties by id. It differs only in using inner product (not L2) and fixed attribute filters (not the
SIFT selectivity regimes).

## Loading into the engine

```bash
build/release/paper_search --build --data data/arxiv/d100k --db data/arxiv/db100k   # cosine, 4 attributes
python3 scripts/arxiv/ask.py "graph neural networks for molecules" --db data/arxiv/db100k \
    --data data/arxiv/d100k --filter "category=cs.LG year>=2020"
build/release/paper_search --db data/arxiv/db100k --data data/arxiv/d100k --eval    # recall@10, latency
```

## Notes

- Subset choice matters for demos: restricting `--archives` to a few large archives keeps categories
  reasonably populated; a uniform sample over everything gives a very skewed category distribution (cs.* is big).
- Model and subset parameters are recorded in `categories.json` and `selection.json`; keep them with the results.
- Memory: embedding 100k papers needs ~150 MB for the vectors (D=384); 1M papers ~1.5 GB. Selection holds the
  sampled papers' text in RAM (~1 KB each).
