# Day 4

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 4 · A — HNSW insert (simple selection) and the debugger

**Learn.** What insert does. Pick the new node’s level. Walk greedily down from the top layer
to find where it belongs. Then, on each of its layers, connect it to the closest nodes found,
and add the reverse link from each of those neighbors back to it. If a neighbor now has too
many links, trim its list back to the limit.
Why a debugger today. Editing neighbor lists is the classic place for segfaults and silent
corruption. A debugger (gdb on Linux, lldb on the Mac) lets you pause the program and
look inside it:

• A breakpoint pauses at a line. bt (backtrace) then shows the chain of calls that led
there, and p x prints a variable.

• A conditional breakpoint pauses only when, say, node == 4217 .
• A watchpoint pauses whenever a piece of memory changes. It is ideal for “who
overwrote this neighbor list?”
You can debug one test directly: run the test binary under gdb with --gtest_filter to
pick a single test. Read: Beej’s Quick Guide to GDB; LLDB tutorial (lldb.llvm.org).

**Build.** insert with simple neighbor selection, bidirectional links, shrink when a list
exceeds M (M0 on level 0; a new node links to M per level), re-zero freed slots.

**Tasks.**
Implement insert : draw the level; greedy descent from the entry point through the
upper layers; on each layer ≤ the node’s level, search_layer with ef_construction,
then keep the M nearest (simple selection for now)
Add links in both directions; if a neighbor’s list goes over M (M0 on level 0), shrink it
and re-zero the freed slots
Update the entry point and max_level when the new node draws a higher level



graph_diag tool: average degree per level. Expect level 0 between M and M0, not

close to M0, once the heuristic arrives tomorrow; compare with hnswlib at the same
settings
Measure SIFT100k (M=16, efC=100): recall@10 ≥ 0.90 at ef=100. If recall is low, grow 1k
→ 10k → 100k and check back-link shrinking and the entry-point update first

**Done when.** SIFT100k (M=16, efC=100): recall@10 ≥ 0.90 at ef=100; graph_diag prints
average degree per level, within a few % of hnswlib’s.

## Day 4 · B — WAL spec, Env, PosixEnv and RecordingEnv

**Learn.** Durability: what write() doesn’t promise. When a program calls write() , the
data does not go to disk. It goes into the operating system’s memory (the page cache),
and the OS writes it out later.

• If your program crashes ( kill -9 ), the OS still writes the data out, so nothing is lost.
• If the machine loses power, anything not yet on disk is gone, and a record may be only
half written.
fsync() forces the data onto the disk and waits until it is there. Two surprises: (1) a new

or renamed file only survives a power cut after you also fsync the directory it lives in; (2)
rename() is atomic: readers see the old file or the new one, never a mix. That gives the
safe way to replace a file: write a temp file, fsync it, rename it, fsync the directory. On
macOS, plain fsync doesn’t even flush the drive’s cache ( F_FULLFSYNC does). On network
file systems fsync behaves differently, so test on node-local disk.
Env. Every file operation in the project goes through one small interface. Tests can then
swap in a fake file system that records each call, or that misbehaves on purpose. Read:
Dan Luu, “Files are hard”; Pillai et al., OSDI ‘14; SQLite “Atomic Commit In SQLite”.

**Build.** docs/wal_format.md ; Env with SequentialFile + PosixEnv ; RecordingEnv
wrapper.

**Tasks.**
Write docs/wal_format.md : file header, record layout, what the CRC covers, the
reader rule (Section 3); ask A to review and approve it
Implement the Env interface and PosixEnv: WritableFile (Append / Sync / Close)
and SequentialFile (Read into the caller’s buffer); Read loops until the buffer is full
or EOF, because one read() may return fewer bytes and Linux caps a call at ~2 GB;
Rename , SyncDir , Truncate , List , Remove , FileSize
RecordingEnv : wraps PosixEnv and logs every call in order



Tests, on node-local disk (not the NFS home dir): write + sync + reopen reads back the
same bytes; rename over an existing file; SyncDir; stream a 1 GB file into a caller
buffer; RecordingEnv logs every call in order

**Done when.** A approves the spec in review; tests for write+sync+reopen, rename-overexisting, SyncDir, streaming a 1 GB file into a caller buffer; RecordingEnv logs every call in
order.
