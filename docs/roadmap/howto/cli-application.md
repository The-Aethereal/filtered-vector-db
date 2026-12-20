# How-to: CLI and the paper-search application (VectorForge)

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

**Approach.** vecdb_cli is a thin layer over VecDB. build opens with SyncPolicy::None ,
loops over Insert, and calls Checkpoint() once at the end; until that checkpoint the build
is not durable, and a crash recovers to the previous checkpoint (or to empty). The
application embeds arXiv titles + abstracts with a sentence-transformers model on the
A100, normalises them, stores year and category as attributes, and loads them with -metric cosine . paper_search.py embeds the query with the same model and calls
vecdb_cli search with a filter.

**Pitfalls.** Downloading the model or data inside a compute-node job (no internet): stage
both on the login node by Day 15. Embedding queries with a different model or without
normalisation from the one used for the corpus. Category values are strings: map them to
dense u32 ids in gen_attrs -style preprocessing and keep the mapping file.

**Test.** CLI: build SIFT10k then search, recall@10 ≥ 0.97 vs brute force; kill mid-build and
reopen. Application: the same query with and without a filter returns plausible titles, and
the output names the strategy the planner chose.
