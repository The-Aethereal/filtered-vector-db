# Integration report (branch wt-int)

All branches wt-t01..wt-t38 are merged (t38 = this plan doc). Debug build is clean (-Werror). Debug ctest: 195 tests, 188 pass, 1 skipped (Vecs.LoadsSift1M, needs data), 7 fail (one fixed since, see below).
ASan: full suite minus Concurrency/PowerLoss run; confirms the heap overflow in item 3.

## Failing tests (not weakened, need an owner)

1. WalFuzzTest.TruncationAnywhereYieldsExactCompletePrefix (t21 test vs reader design)
   `test_wal_fuzz.cc:168: rd.state() == Clean(0), expected TornTail` for "wal 2 cut 0".
   A zero-byte segment is reported Clean by the reader (wal_reader.cc: `d.empty() ? Clean : TornTail`, ReplayWal agrees). The test expects TornTail for every cut < header size including 0. Decide: reader semantics (empty file = clean) or test (cut 0 is Clean).
2. SnapshotFuzzTest.MetadataValidCrcRandomCorruptionNeverCrashes: SEGFAULT; ASan: heap-buffer-overflow in MetadataStore::load (metadata_store.cc:134, the `col[id] != value` loop added by t22). `bm.maximum() >= col.size()` is checked, but a corrupt-yet-"valid" bitmap iterated by roaring can still read out of range (serializedSizeInBytesSafe does not fully validate the bitmap). Needs a real fix in t22's load validation (e.g. validate with a bounded copy / check cardinality before iterating).
3. SnapshotFuzzTest.MetadataSemanticallyBadSectionsAreRejected: `C++ exception "failed alloc while reading"` from Roaring::readSafe (roaring.hh:758) inside MetadataStore::load: readSafe throws on bad input, load must not let it escape (catch, or pre-validate). Same code as t22 branch, not an integration artifact.
4. PowerLossTest.EveryRecordKeepsEveryAckedRecord / EveryNKeepsEverythingUpToLastCheckpoint (t02 test vs t07 planner): "id N does not find itself by its vector". `VecDB::Search(vec, 1, True{})` now defaults to Strategy::Auto; with many tombstones (e.g. 8 live of 36 nodes) the planner picks TraversePermissive with budget 2|S| = 16 distance computations and returns a wrong, approximate neighbour (no Pre fallback because it returned >= want hits). Explicit Pre and k=200 find the id. Decision: planner should not choose a budgeted traversal when |S| is tiny relative to k/ef (raise pre cutoff or use live-count), or the test should search with Strategy::Pre. Reproduce: `build/debug/powerloss_loop --iters 30 --seed 1000`.
5. ConcurrencyTest.ReadersWhileWriterInsertsRemovesCheckpoints: Timeout (300 s), not a deadlock (gdb): writer starvation. 4 reader threads hold state_mutex shared nearly continuously (glibc rwlock prefers readers), the checkpoint thread holds writer_mutex while waiting for the exclusive lock, and the test's writer thread blocks on writer_mutex. Needs a decision: writer-preferring lock (pthread_rwlock with PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP, or a gate/ticket), or make the test's checkpointer/readers back off. Searches also got slower because Auto now plans per query.

Fixed during integration: DbTest.Basics expected `Compact()` == NotImplemented; Compact is implemented (t08), assertion updated to `ok()`.

## Notable resolutions
- db.cc: t06 locking base (writer_mutex, mutable shared_mutex state_mutex, SetPoison/GetPoison); t04 erase + stats() under shared lock; t07 Search via search_filtered (Auto = planner); t08 Compact re-locked (writer_mutex then exclusive state_mutex, SetPoison); t32 from_chars + InvalidArgument on option mismatch; t27 dist_for(metric, detect_simd()).
- distance: one cosine_dist_scalar, cosine_dist(AVX2) -> cosine_dist_avx2 (from main), dist_for from t27, simd_name + VECDB_SIMD override from t33. detect_simd() now returns AVX2 when the CPU supports it (was always Scalar), so db/tools use AVX2 by default.
- hnsw.cc:233 (HnswIndex::load wrapper) and bench_filtered's BruteForce still use l2_sq(); non-L2 metrics rely on the caller passing the right DistFn (db.cc does).
- CMake: union of all lists; bm foreach = bm_smoke bm_bitmap bm_distance bm_hnsw bm_wal; src/db/c_api.cc compiled once for vecdb_c and into vecdb_tests (not vecdb_core); added CMAKE_POSITION_INDEPENDENT_CODE ON so libvecdb_c.so links the static CRoaring.
- scripts/ground_truth.py, kmeans.py: t25 numpy rewrite + t28 raw_paths dataset lookup.
- ADR: t27's metrics ADR renumbered 0005 -> 0012 (0005 stays WAL format v1); README index updated.

## Follow-up (maintainer, 2026-12-20 evening)
All 6 failures fixed without weakening any test; branches wt-t39..t44 merged; MIT LICENSE added.
- Empty WAL segment: 0 bytes = `Clean` (nothing to truncate), 1–27 bytes = torn header. Spec (wal_format.md §5) and test updated.
- Snapshot metadata/live bitmaps: new `read_bitmap_untrusted` (src/meta/roaring_util.h): size check → C `portable_deserialize_safe` (no throw) → `roaring_bitmap_internal_validate`. Fixes the heap overflow and the uncaught throw.
- Power-loss loop + crash harness verified presence with an approximate search (Auto → budgeted permissive). Verification now uses exact `Strategy::Pre`.
- Concurrency starvation: glibc `shared_mutex` prefers readers. Added a turnstile mutex (writer preference) via `Impl::ReadLock()/WriteLock()`.
- Close() (wt-t40) ported to writer_mutex → state lock + SetPoison.
Result: 213/213 pass on gcc debug, gcc asan, clang debug, release; tsan subset (Concurrency|Db|Checkpoint|Compaction) 25/25.
