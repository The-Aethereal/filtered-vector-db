# Demo script: filtered arXiv paper search (video)

Goal (~2 min): the same query with and without a filter, showing titles, distances and what the
engine did. Everything below is built from the dataset pipeline's output in `data/arxiv/`
(`base.fvecs`, `attrs.ivecs` with columns `category,year`, `ids.tsv` = `id<TAB>title`,
optional `vocab.tsv` = `attr<TAB>name<TAB>id`, e.g. `category<TAB>cs.LG<TAB>3`).

## Setup (off camera)
```
cmake --preset release && cmake --build --preset release --target paper_search
build/release/paper_search --build --data data/arxiv --db /tmp/papersdb --attrs category,year
```

## Scene 1: text query, with and without the filter (needs sentence-transformers)
```
python3 scripts/arxiv/ask.py "graph neural networks for molecules" \
    --filter "category=cs.LG year>=2020" --db /tmp/papersdb --data data/arxiv
```
Say: "First the unfiltered top 10, then the same query restricted to cs.LG papers from 2020 on.
The tool prints the strategy requested and the search stats (distance computations, whether the
engine fell back to an exact pre-filter)."

## Scene 2: interactive REPL on stored query vectors (no Python needed)
```
build/release/paper_search --db /tmp/papersdb --data data/arxiv --query-fvecs data/arxiv/query.fvecs
> q 0
> q 0 category=cs.LG
> q 0 category=cs.LG year>=2020
> q 0 category=cs.CV,cs.LG year>=2018 year<=2021
> q 0 year>=2024 category!=cs.LG
> quit
```
Point out: filter narrows (selectivity drops), results change, distances rise, and the strategy /
fallback line shows how the engine coped with the very selective ones.

## Scene 3: strategy comparison (optional)
Restart with `--strategy pre`, then `--strategy strict`, and run the most selective filter again;
mention the recall/QPS plots in the README.

## Notes
- `paper_search` does not expose the planner's own choice (VecDB does not return it); it prints the
  requested strategy plus `SearchStats`. Once VecDB reports the chosen strategy, print it in
  `run_query`.
- Filter terms are AND-ed; `a=x,y` means IN; values come from `vocab.tsv`, else must be integers.
