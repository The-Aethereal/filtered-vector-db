# Day 17

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 17 · ↔ — Reproducibility (Gate 3) and arXiv embeddings

**Learn.** Nothing new. Reproducibility: a result only counts if it shows up again. Rerun on
another day, ideally on another node of the same type, and compare. Anything that moves
more than a few percent, or looks strange, needs a written explanation. Anomalies are
often the most interesting findings.



The application (VectorForge FR10). Embed paper titles + abstracts with a sentencetransformers model on the A100, normalise them, and load them with year and category as
metadata. Pretrained embedding models are explicitly allowed by the VectorForge rules;
the model only produces vectors and is not part of the engine.

**Build.** Rerun on another day (ideally another node of the same type); explain anomalies; B:
embed the arXiv data and bulk-load it with vecdb_cli build --metric cosine ; buffer.

**Tasks.**
Rerun the final benchmarks on another day (ideally another node of the same type)
Gate 3: every point within ±5% QPS and ±0.005 recall
Write an explanation for every anomaly
B: scripts/embed_arxiv.py as a GPU sbatch job: embed titles + abstracts (up to ~1M
papers, or a 200k subset if time is short); store year and category as metadata
attributes; load with vecdb_cli build --metric cosine
Buffer: finish anything that slipped

**Done when.** Gate 3: every point reproduces within ±5% QPS and ±0.005 recall; each
anomaly has a written explanation; the arXiv DB is built and checkpointed.
