# 0011 — hnswlib only in scripts/hnswlib_ref.py, as a referee

Date: 2026-12-20 · Status: accepted

**Decision.** hnswlib is used only in `scripts/hnswlib_ref.py`, which prints the same table as
`tools/graph_diag` so graph stats and recall can be compared. It is never linked into the engine and is not a
CMake dependency.

**Why.** VectorForge forbids FAISS, hnswlib and similar libraries in the engine (AGENTS.md). It is still the
best independent check that our HNSW is not subtly wrong.

**Consequence.** The script needs `pip install hnswlib` on the machine that runs it, outside the build. Results
are comparisons, not part of any test.
