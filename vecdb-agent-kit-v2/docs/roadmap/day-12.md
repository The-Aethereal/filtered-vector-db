# Day 12

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 12 · ↔ — Buffer, CLI and Gate 2

**Learn.** No new topic. Gate 2 is a health check on the project itself: is CI green, including
the ASan job, and where are you against the plan? An ADR (architecture decision record)
is a short note saying what was decided and why. Future you, and interviewers, can then
see the reasoning behind each cut.
The CLI (VectorForge FR6, FR8). vecdb_cli build is the bulk-load path: open with
SyncPolicy::None , loop over Insert, then call Checkpoint() once at the end so the
result is durable. Reusing the tested Insert path avoids a second bulk-write
implementation. A bulk build is not durable until that final checkpoint.

**Build.** Buffer; CI’s ASan job adds 20 crash iterations; README skeleton; B (~half day):
tools/vecdb_cli.cc with bulk build , insert , delete , search , checkpoint , stats .

**Tasks.**
Finish anything that slipped
B: implement tools/vecdb_cli.cc : build --fvecs <file> --dir <db> [--attrs
<file>] [--M] [--efc] [--metric] ; insert ; delete ; search --k <K> [--filter
"<expr>"] [--strategy] ; checkpoint ; stats
CLI tests: build on SIFT10k then search gives recall@10 ≥ 0.97 vs brute force; kill
build midway, reopen → recovers to the last checkpoint (or to empty if none was
written)



Add 20 crash-harness iterations to CI’s ASan job
README skeleton (structure from Section 7)
Write docs/adr/0002-scope.md : status vs plan and any cuts taken
Gate 2 decision: still behind → take cuts 4–7 from the cut list

**Done when.** Gate 2: CI green incl. ASan; docs/adr/0002-scope.md records status vs plan
and any cuts taken from the cut list; vecdb_cli build + search and its kill-and-reopen
test pass.
