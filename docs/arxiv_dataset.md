# arXiv embedding dataset (Day 17 part B, demo data for Day 18)

Vectors from paper titles + abstracts with a pretrained sentence-embedding model (allowed by VectorForge;
the model only produces vectors and is not part of the engine). Scripts: `scripts/arxiv/`.

## Steps (run from the repo root)

1. **Download by hand** (no scraping): Kaggle dataset "Cornell-University/arxiv"
   (https://www.kaggle.com/datasets/Cornell-University/arxiv), file `arxiv-metadata-oai-snapshot.json`
   (JSON Lines, ~4 GB, ~2.5M papers; CC0). Needs a Kaggle login in the browser, or `kaggle datasets download`
   if the human sets up the Kaggle CLI. Put it outside git, e.g. `data/arxiv/raw/`.
2. **Select** (stdlib only):
   `python3 scripts/arxiv/select_subset.py --input data/arxiv/raw/arxiv-metadata-oai-snapshot.json --out data/arxiv/d100k --n 100000 --queries 1000 --archives cs,math,stat,physics,q-bio,eess`
   Deterministic reservoir sample (`--seed`) of papers with a year, a title and an abstract of at least 200 chars.
   `--archives` filters on the primary category's archive (text before the dot); empty keeps everything.
   Queries are held-out papers: never in the base set.
3. **Embed** (optional dependency, GPU recommended; the human must approve the install):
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
| `categories.json` | | `categories[i]` = name of category_id i, `clusters[i]` = name of cluster_id i, and the model name |
| `papers.jsonl`, `selection.json` | | intermediate (full text, selection parameters) |
| `gt/<filter>.ivecs` | Q x 10 | exact top-10 base ids by cosine, best first, `-1` pads |
| `gt/<filter>_card.ivecs` | Q x 1 | number of base rows passing the filter |

Filters in `gt/`: `all`; `cat<id>` for the 5 most frequent categories; `year2000`, `year2015`, `year2022`
(year >= Y); `cat<top1>_year2022` (combined). Change with `--top-cats`, `--years`.
`gt.py` follows `scripts/ground_truth.py`: float32 matmul picks k+50 candidates, final order by exact float64
score, ties by id. It differs only in using inner product (not L2) and fixed attribute filters (not the
SIFT selectivity regimes).

## Loading into the engine

Bulk-load `base.fvecs` with the cosine metric (`vecdb_cli build --metric cosine`, as the Day 17 roadmap
says), with `attrs.ivecs` columns as metadata (category, year, month, cluster). The CLI is not in this branch;
adapt whatever loader reads `sift_base.fvecs` + `attrs.ivecs` once it exists. Note that the engine may
normalise itself for cosine; the vectors are already unit length so either way is fine.

## Notes

- Subset choice matters for demos: restricting `--archives` to a few large archives keeps categories
  reasonably populated; a uniform sample over everything gives a very skewed category distribution (cs.* is big).
- Model and subset parameters are recorded in `categories.json` and `selection.json`; keep them with the results.
- Memory: embedding 100k papers needs ~150 MB for the vectors (D=384); 1M papers ~1.5 GB. Selection holds the
  sampled papers' text in RAM (~1 KB each).
