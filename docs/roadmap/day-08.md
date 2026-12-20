# Day 8

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 8 · A — Four filter strategies and the search budget

**Learn.** Today is the heart of the project: searching with a filter (“nearest vectors where
category = shoes”). Selectivity (s) is the fraction of vectors that pass. There are four ways
to do it:

• Pre-filter. List the vectors that pass, then compare the query with every one. Exact,
and cheap when few pass, but the cost grows with the number that pass.

• Post-filter. Run a normal search for extra results, then drop those that fail. Fine when
most pass. When few pass you’d have to fetch an enormous number, so with a cap on
that number, recall collapses.

• Strict traversal. Walk the graph, but only step onto nodes that pass. Fast, but when
few pass, the roads between passing nodes disappear and the search gets stuck on
an island.

• Permissive traversal. Walk through every node but only collect the ones that pass. It
doesn’t get stuck, but at low selectivity it walks a long way per useful find. So it needs
a budget (a maximum number of distance computations), after which it stops and the
planner falls back to pre-filter.
ACORN’s paper (§1–4) explains why graphs break apart under filters. Qdrant’s “Filtrable
HNSW” article is a readable, practical take. Read: ACORN, Patel et al. SIGMOD ‘24 (§1–4);
Qdrant “Filtrable HNSW” article.

**Build.** Pre (iterate the selected bitmaps), post (ef’ = min(2048, max(ef, α·k/s)) then filter),
strict + permissive traversal through Pred + FilterMode (strict starts from the level-0
entry even when it fails the filter, but never returns it); each strategy uses its cheapest
predicate form (see How-to: Metadata); max_dist_comps budget; every strategy returns
min(k, |S|) results.

**Tasks.**



Implement the four strategies behind one signature; each fills SearchStats . Pre:
iterate the selected bitmaps, exact distances, top-k heap. Post: ef’ = min(2048,
max(ef, α·k/s)), then drop non-passing results. Strict and permissive traversal through
Pred + FilterMode ; upper layers unfiltered, only level 0 filtered

Strict: the level-0 entry from the upper layers usually fails the filter at low s. Start from
it anyway (expand, never return), or strict returns nothing for a reason unrelated to
percolation
Give each strategy its cheapest predicate form: traversal uses a plain bitset built once
per query (or the cluster mask for cluster filters); pre-filter iterates the bitmaps
directly
max_dist_comps budget (start at 2 × |S|) and a budget_hit flag

Every strategy returns min(k, |S|) results
Tests: at s = 100%, all four return the same top-10 as unfiltered search; pre-filter recall
= 1.0 at every s; a filter with 7 matches returns 7, with no fallback; SIFT100k at 0.1%:
permissive stops at its budget and sets budget_hit

**Done when.** At s = 100% all four return the same top-10 as unfiltered search; pre-filter
recall = 1.0 at every s; a filter with 7 matches returns 7 without a fallback; on SIFT100k at s
= 0.1%, permissive traversal stops at its budget and sets budget_hit .

## Day 8 · B — Snapshots (SectionWriter / SectionReader)

**Learn.** Snapshots. A snapshot is a saved copy of the whole index, so startup doesn’t have
to replay millions of log records or spend 10+ minutes rebuilding.
Loading fast is about big reads. Use a read loop per section (repeat read() until the
buffer is full or EOF: one call can return fewer bytes than asked) that pours the bytes
straight into the memory buffer the index will use, with no copying through temporary
strings. A 512 MB section loads in about a second from local disk.
Why not mmap (mapping the file into memory)? A read-only mapping can’t grow, but
Insert() right after Open() needs to append to those arrays.
Saving safely: write snap.tmp → fsync → rename to the final name → fsync the directory.
Each section has its own checksum, so damage is caught on load. Each component writes
and reads its own sections; the storage layer only handles numbered, checksummed
blocks and knows nothing about graphs or bitmaps. Read: man 2 read ; Crotty et al., “Are
You Sure You Want to Use MMAP in Your DBMS?” (CIDR ‘22).




**Build.** SectionWriter / SectionReader with CRCs, tmp+fsync+rename+SyncDir;
HnswIndex::save/load and MetadataStore::save/load written with A, with load()
returning Result<std::unique_ptr<...>> .

**Tasks.**
SectionWriter / SectionReader: numbered sections, each with a CRC; header and
footer; commit() : snap.tmp → fsync → rename → SyncDir
With A: HnswIndex::save/load and MetadataStore::save/load ; each component
owns its section layout; output must be deterministic (sorted maps, zeroed slots);
load() returns Result<std::unique_ptr<...>> so a bad section is reported, not
thrown
Load each section with SequentialFile::Read straight into 64-byte-aligned buffers
Tests: save(load(f)) is byte-identical; SIFT1M snapshot (from the overnight build)
loads in < 5 s with peak RSS < 1.2 × index size; Insert() works right after load

**Done when.** save(load(f)) is byte-identical; SIFT1M snapshot (from the overnight build)
loads in < 5 s with peak RSS < 1.2 × the index size (no whole-file copy); Insert() works
right after load.
