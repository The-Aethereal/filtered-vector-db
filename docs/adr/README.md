# Architecture decision records

Short records of decisions that are costly to change. Each has Decision, Why, Consequence.

| # | Title | Status |
|---|---|---|
| 0001 | Local-first development while the cluster is unreachable | accepted |
| 0002 | HNSW index, stateless levels, flat level-0 array | accepted |
| 0003 | Exact selectivity; four strategies, budget, Pre fallback | accepted |
| 0004 | CRoaring via FetchContent | accepted (A to confirm) |
| 0005 | WAL format v1 | accepted |
| 0006 | WAL segments: whole-segment validation, new segment per Open | accepted |
| 0007 | Poison on WAL I/O failure, no fsync retry | accepted |
| 0008 | Snapshot format, atomic write, no mmap, keep 2 | accepted |
| 0009 | VecDB pimpl + one mutex (shared_mutex planned) | accepted |
| 0010 | AVX2 via target attributes | accepted (not yet implemented) |
| 0011 | hnswlib only as a referee script | accepted |
| 0012 | Metrics: cosine stores raw vectors and uses a cosine kernel | accepted (A to confirm) |

To add one: copy the newest file, take the next number, add a row here.
