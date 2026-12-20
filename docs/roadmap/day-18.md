# Day 18

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 18 · A — README, DESIGN.md and the paper-search demo

**Learn.** Writing for a reader. The README is what an interviewer or judge actually sees.
Lead with the chart and a three-sentence reading of it. Test the quickstart by having
someone else follow it word for word. Optional: pybind11 wraps C++ functions so Python
code can call them. Read: Section 7, README structure.

**Build.** README results + VectorForge FR1–FR10 table; top-level DESIGN.md ;
scripts/paper_search.py (FR10); optional pybind11 bindings.

**Tasks.**
scripts/paper_search.py : embed the user’s text query with the same model, call
vecdb_cli search with a filter such as category IN {cs.LG} AND year >= 2020 ,

print the titles and the strategy the planner chose; demonstrate the same query with
and without filters
README results section: headline chart at the top with a three-sentence reading;
per-regime small multiples, component-count and directed-reachability plot, SIMD
table, thread-scaling plot; VectorForge 1k/10k/100k/1M table and M/efC trade-off



plots; Recall@K note; FR1–FR10 requirements table
Write top-level DESIGN.md (contents in Section 7)
Quickstart in 4 commands: clone, cmake --preset release ,
scripts/fetch_sift.sh , bench_filtered --dataset sift100k

Have someone else follow it and reproduce the 100k chart
Optional: pybind11 bindings

**Done when.** Someone else can clone, build, fetch data and reproduce the 100k chart with
4 commands; paper_search.py runs filtered and unfiltered queries live; DESIGN.md
complete.

## Day 18 · B — Durability guarantees and crash-testing write-up

**Learn.** State guarantees exactly. Say precisely what was tested (process crashes,
simulated power loss, fsync order) and what wasn’t (real power loss, disk firmware that
lies about flushing, network file systems). Optional: NEON is ARM’s version of SIMD (4
floats per register), for the Mac. Read: Section 7, durability guarantees wording.

**Build.** Durability guarantees + crash-testing write-up; ADR 0003; optional NEON kernel on
the Mac.

**Tasks.**
Durability guarantees section, worded precisely (see Section 7), including: a bulk
build is not durable until its final checkpoint
Crash-testing write-up: kill -9 harness, fault-injection runs, RecordingEnv order
checks; state that kill -9 alone proves nothing about fsync
Write docs/adr/0003-vectorforge.md : the VectorForge additions (cosine kernel, CLI
with bulk build, paper-search application, scaling benchmarks, DESIGN.md) and why
none of them changes the core research question
Optional: NEON kernel on the Mac, passing the same accuracy test

**Done when.** Guarantees stated precisely (see Section 7); ADR 0003 committed; NEON
passes the same accuracy test if attempted.
