# Architecture decision records

Short records of decisions that are costly to change. Each has Decision, Why, Consequence.

| # | Title | Status |
|---|---|---|
| 0001 | Local-first development while the cluster is unreachable | accepted |
| 0002 | HNSW index, stateless levels, flat level-0 array | accepted |
| 0003 | Exact selectivity; four strategies, budget, Pre fallback | accepted |
| 0004 | CRoaring via FetchContent | replaced by 0019 |
| 0005 | WAL format v1 | accepted |
| 0006 | WAL segments: whole-segment validation, new segment per Open | accepted |
| 0007 | Poison on WAL I/O failure, no fsync retry | accepted |
| 0008 | Snapshot format, atomic write, no mmap, keep 2 | accepted |
| 0009 | VecDB pimpl + writer mutex, shared_mutex readers, writer-priority turnstile | accepted (implemented) |
| 0010 | AVX2 via target attributes (+ NEON, runtime dispatch) | accepted (implemented) |
| 0011 | hnswlib only as a referee script | accepted |
| 0012 | Metrics: cosine stores raw vectors and uses a cosine kernel | accepted (A to confirm) |
| 0013 | WAL header v2 records the metric | accepted (implemented) |
| 0014 | WAL header v3 records the attribute names | accepted (implemented) |
| 0015 | The engine stores its settings in vecdb.meta | accepted (implemented) |
| 0016 | Checkpoint and compaction run next to searches; automatic maintenance | accepted (implemented) |
| 0017 | A batch insert shares one fsync and is not atomic | accepted (implemented) |
| 0018 | Planner v3: strict traversal needs matches denser near the query | accepted (implemented) |
| 0019 | Dependencies are small downloads with checksums, not Git clones | accepted (implemented) |

To add one: copy the newest file, take the next number, add a row here.
