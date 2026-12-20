# Day 9

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 9 · A — First sweep and percolation diagnostics

**Learn.** Percolation explains why strict traversal suddenly breaks. Each node has on
average d̄ neighbors at level 0. That’s at most M0 = 32, and usually fewer because the
heuristic prunes; measure it. If a fraction s of nodes pass the filter, a node keeps about d̄ ×
s passing neighbors.

• While that number is well above 1, the passing nodes still form one big connected web.
• When it drops below about 1 (s ≲ 1/d̄: about 3% only if d̄ = 32, higher for a pruned
graph), the web shatters into many small islands, like a sponge that stops letting
water through once too few holes connect.
The greedy search lands on one island and can’t reach the others, so recall falls off a cliff.
Correlated filters break later and anti-correlated ones earlier.
You’ll see this directly by counting connected pieces with union-find, a simple structure
that tracks which group each node belongs to. Union-find ignores edge direction, but
search follows out-edges only. So also measure directed reachability: what fraction of
passing nodes a search starting at the entry point can actually reach. That number is what
predicts strict recall. Read: Section 5, “Filter strategies and why traversal disconnects”.




**Build.** First full sweep on 100k with 1,000 queries (5 s × 4 strategies, independent +
correlated); budget-hit points marked in the JSON; graph_diag --components = unionfind on the passing-induced level-0 subgraph; mean level-0 degree d̄ and directed
reachability from the entry point.

**Tasks.**
First full sweep on SIFT100k: 1,000 queries, 5 selectivities × 4 strategies, independent
+ correlated regimes; mark budget-hit points in the JSON (don’t hide them)
graph_diag --components : union-find over the passing-only level-0 graph; also mean

level-0 degree d̄, and the fraction of passing nodes reachable by BFS along out-edges
from the level-0 entry
Preliminary chart in the PR. Expect one giant component at 10% and fragments at 1%
and 0.1%
If the chart looks flat or odd, re-check the ground truth (Gate 0) before anything else

**Done when.** Preliminary chart in the PR; component counts show the knee: one giant
component at 10%, fragmentation at 1% and 0.1%; directed reachable fraction plotted
next to strict-traversal recall; knee compared with 1/d̄.

## Day 9 · B — Checkpoint, retention and fallback recovery

**Learn.** A checkpoint means: take a snapshot, then start a fresh WAL file, so recovery only
replays what came after the snapshot. Each record has an LSN (log sequence number), its
position in the diary.
The dangerous mistake is deleting old files too early. Keep the newest two snapshots and
every WAL file newer than the older one. If the newest snapshot turns out to be damaged,
you fall back to the older one, replay forward and lose nothing. Delete only what is older
than that fallback, and only after the new snapshot is safely on disk (Append → Sync →
Rename → SyncDir).
Recovery: pick the newest snapshot whose checksums all verify and whose load() calls
succeed (they return Result<std::unique_ptr<...>> , so a bad snapshot is detected
without exceptions), then replay every WAL record with a higher LSN.
Locks. Checkpoint() takes writer_mutex first, then shared_mutex exclusively (always
in that order, never the reverse). Nobody reads or writes while it runs, no WAL append can
interleave with the snapshot or the rotation, and the snapshot can’t capture half-changed
data or an LSN whose record isn’t applied yet. Read: Section 5, “Snapshot and
checkpoint”.




**Build.** Checkpoint() under writer_mutex → shared_mutex (exclusive): Sync the
current WAL segment → snapshot → new WAL segment (SyncDir before its first ack) →
retention (keep two snapshots and every segment newer than the older one); recovery
picks the newest valid snapshot, falls back.

**Tasks.**
Checkpoint() : acquire writer_mutex , then shared_mutex exclusively

Sync the current WAL segment first: under EveryN the snapshot would otherwise
cover records that no WAL holds, and the fallback snapshot would lose them
Write the snapshot → start a new WAL segment at lsn + 1 (header Sync → SyncDir
before any record in it is acked) → apply the retention rule (keep the 2 newest
snapshots + every segment newer than the older one)
Recovery: newest snapshot whose header, section CRCs, footer and component
load() calls verify; otherwise fall back to the previous one; replay every record with
LSN > the snapshot’s LSN
Tests: snapshot at 50k, insert 10k more, crash, recover → graph byte-identical to a nocrash run; two checkpoints, corrupt the newest snapshot → recovery uses the
previous one + retained segments, no lost records; RecordingEnv shows Append →
Sync → Rename → SyncDir before any deletion, and under EveryN the WAL Sync
before the snapshot is written

**Done when.** Snapshot at 50k, insert 10k more, crash, recover: graph byte-identical to a nocrash run; after two checkpoints, corrupt the newest snapshot → recovery uses the
previous one + retained segments with no lost records; RecordingEnv shows Append →
Sync → Rename → SyncDir before any deletion; under EveryN, the WAL Sync comes
before the snapshot is written.
