# The test purge of v1.1

230 tests in v1.0.1. 21 deleted or merged into another, 12 made faster, 197 kept as they were. v1.1 added its own; 232 run now.

| Debug build, same machine | v1.0.1's suite as it ran | the same with files in memory | after the purge |
|---|---|---|---|
| sum of all test times | 657 s | 107 s | **27 s** |
| tests over 1 s | 21 | 24 | 8 |
| `ctest -j 6` | about 200 s | 28 s | **5 s** |
| line coverage of `src/` | | 96.31 % | **96.31 %** (3,028 of 3,144 lines, as before) |

The middle column already contains v1.1's new tests, so the comparison is on equal terms. Most of the 657 s was waiting for this laptop's
disk: four tests with thousands of fsyncs took 543 s.

## What made it fast, without checking less

1. **Temporary databases in memory** (`TMPDIR=/dev/shm`, set by CMake where it exists). The durability tests simulate power loss above
   the file system; what a real disk does is not part of them. `kill -9` on a real disk stays in `scripts/crash_loop.sh`, and the bug hunt
   fills a real (small) file system.
2. **`-Og` in the debug, asan and tsan presets**: GCC's level for debugging. Assertions and sanitizers are unchanged.
3. **One process for the six `FilterStrategies` and four `LocalProbe` tests.** `ctest` started one per test, and each built the same index again.
4. **Smaller data where size adds no strength:**
   - `DbTest.Gate1ReopenGivesIdenticalResults`: 20,000 -> 4,000 vectors. Replay rebuilds the same graph or it does not. `tools/gate1.cc` does it with 100,000.
   - `CheckpointTest.SnapshotPlusWalReplay...`: 6,000 -> 2,500 vectors, still compared byte by byte.
   - `MetadataDifferential.RandomPredicates...`: 200,000 -> 70,000 rows, still more than one 65,536-row bitmap container.
   - `EnvTest.StreamsALargeFile...`: 1 GiB -> 40 MiB, now with a buffer size that leaves a short last read.
   - The recall tests keep their size and thresholds.

A hang now fails after 5 minutes instead of 20.

## Deleted or merged

| Test | Why it can go | What still covers it |
|---|---|---|
| `Smoke.RoaringLinks` | tests the CRoaring library | every metadata test uses it |
| `Smoke.Version` | compared a constant with a copy of itself | the version comes from CMake; `cli_smoke` runs `--version` |
| `Interfaces.FilterExprIsCopyable` | tests `std::variant` | `FilterParse.*` copies filters |
| `Interfaces.StubsReportNotImplemented` | the stubs are gone since day 5 | `HardeningTest.OpenValidatesDimAndSchemaSize`, `WalWriterTest.CreateRejectsBadArgsAndMissingDir` |
| `Interfaces.StatusAndResult` | tests a getter | error texts are checked in `HardeningTest`, `MaintenanceTest`, `FilterParse.Errors` |
| `Vecs.LoadsSift1M` | skipped in CI, prints numbers for a person to compare | `Vecs.ReadsFloatVectors`, Gate 0 |
| `FaultEnvTest.FailedSyncPoisonsWal`, `...FailedAppendPoisonsWal` | repeat two WAL tests | `WalWriterTest.SyncFailurePoisons`, `AppendFailurePoisons`; the simulator itself: `FailAfterNCountsCalls` |
| `HnswInsert.BuildIsDeterministic` | weaker than comparing files | `CheckpointTest.SnapshotPlusWalReplayIsByteIdenticalToNoCrashRun`, `SnapshotTest.HnswRoundTripIsByteIdenticalAndSearchesMatch` |
| `HardeningTest.DestructorSyncsToo` | merged | `CleanCloseIsDurableUnderSyncNone` closes once by hand and once by destructor |
| `DeletesTest.ThirtyPercentNeverReturnedAndRecall` | merged | `DeletedNeverReturnedAndRecallHoldsAlsoAfterReopen` checks the same before and after the reopen |
| `MetadataSmall.TrueIsLive`, `EqRespectsLive`, `In`, `RangeInclusive`, `AndOr`, `NotIsAgainstLive`, `NotRelativeToLiveNotUniverse`, `DeeplyNested` | single examples of what the differential test does 200 times | `MetadataDifferential.RandomPredicatesMatchNaiveScan`: random AND/OR/NOT/IN/ranges with rows that are not live |
| `MetadataSmall.CardinalityAfterOverwrite` | combination of two others | `PutOverwriteMovesBitmap`, `CardinalityMatchesEval` |
| `MetadataEdge.RangeLoGreaterThanHiIsEmpty` | repeated | `CardinalityMatchesEval` has such a range; `ManyDistinctValues`; the parser refuses it (`FilterParse.Errors`) |

## Is the smaller suite still a good guard?

`scripts/mutation_check.py` breaks one important line at a time in a copy of the repository and runs the suite: fsync per record, poisoning, order of
sync and rename, checksums, retention, the commit point of a compaction, torn tails, the budget and fallback of a search, the planner's
density rule and so on.

All 25 are caught. The first full run was worth it:

- After the purge no test ran the planner's look around the query inside `search_filtered` (3 lines). `FilterStrategies.AutoLooksAroundTheQuery` does now.
- One mutant survived, and v1.0.1's suite would not have caught it either: strict traversal could measure nodes that fail the filter. The
  results stay right, only the reason to use it is gone. `FilterStrategies.StrictMeasuresOnlyPassingNodes` checks the exact count.

`ConcurrencyTest` once hung under WSL2 because a checkpoint held every lock during slow fsyncs. Searches no longer wait for
that (ADR 0016), and `MaintenanceTest` proves it with a gate instead of a clock.

**Stability:** 20 of 20 runs passed: 10 on a quiet machine (4.5 to 5.1 s each), 10 while every core was busy and two sanitizer builds ran
(10.0 to 12.8 s). Address, undefined-behaviour and thread sanitizers and a Clang build pass as well.
