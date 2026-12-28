cmake_minimum_required(VERSION 3.25)
project(vecdb VERSION 1.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(VECDB_BUILD_TESTS "Build unit tests" ON)
option(VECDB_BUILD_BENCH "Build Google Benchmark micro-benchmarks" ON)
option(VECDB_FUZZ "Build the libFuzzer WAL reader target (clang only)" OFF)
set(VECDB_SANITIZE "" CACHE STRING "Sanitizer: '', 'address' (ASan+UBSan) or 'thread' (TSan)")

include(cmake/Warnings.cmake)
include(cmake/Sanitizers.cmake)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)  # libvecdb_c.so links the static core + CRoaring
include(cmake/Dependencies.cmake)   # GoogleTest, Google Benchmark, CRoaring (FetchContent)

# ---- core library (grows module by module: core, distance, index, meta, storage, query, db) ----
add_library(vecdb_core
  src/core/version.cc
  src/core/status.cc
  src/distance/scalar.cc
  src/distance/avx2.cc
  src/distance/neon.cc
  src/index/hnsw.cc
  src/index/graph_stats.cc
  src/query/strategies.cc
  src/query/planner.cc
  src/query/local_probe.cc
  src/meta/metadata_store.cc
  src/meta/filter_eval.cc
  src/meta/filter_parse.cc
  src/storage/snapshot.cc
  src/storage/crc32c.cc
  src/storage/wal_writer.cc
  src/storage/wal_reader.cc
  src/storage/posix_env.cc
  src/storage/recording_env.cc
  src/storage/fault_env.cc
  src/db/settings.cc
  src/db/db.cc
)
target_include_directories(vecdb_core
  PUBLIC ${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/src)  # src/: internal headers (student project)
target_link_libraries(vecdb_core PUBLIC roaring::roaring)
vecdb_set_warnings(vecdb_core)
vecdb_set_sanitizers(vecdb_core)
set_source_files_properties(src/core/version.cc PROPERTIES COMPILE_DEFINITIONS VECDB_VERSION="${PROJECT_VERSION}")

# ---- C API shared library (python/vecdb.py loads libvecdb_c.so via ctypes) ----
add_library(vecdb_c SHARED src/db/c_api.cc)
set_target_properties(vecdb_core vecdb_c PROPERTIES POSITION_INDEPENDENT_CODE ON)  # core is linked into the .so
target_link_libraries(vecdb_c PRIVATE vecdb_core)
vecdb_set_warnings(vecdb_c)
vecdb_set_sanitizers(vecdb_c)

# ---- tests ----
if(VECDB_BUILD_TESTS)
  enable_testing()
  add_executable(vecdb_tests
    tests/unit/test_distance.cc
    tests/unit/test_dispatch.cc
    tests/unit/test_vecs.cc
    tests/unit/test_brute_force.cc
    tests/unit/test_hnsw.cc
    tests/unit/test_components.cc
    tests/unit/test_filter_strategies.cc
    tests/unit/test_planner.cc
    tests/unit/test_local_probe.cc
    tests/unit/test_metadata.cc
    tests/unit/test_env.cc
    tests/unit/test_wal_writer.cc
    tests/unit/test_wal_reader.cc
    tests/unit/test_wal_fuzz.cc
    tests/unit/test_fault_env.cc
    tests/unit/test_db.cc
    tests/unit/test_snapshot.cc
    tests/unit/test_snapshot_fuzz.cc
    tests/unit/test_checkpoint.cc
    tests/unit/test_deletes.cc
    tests/unit/test_concurrency.cc
    tests/unit/test_compaction.cc
    tests/unit/test_review_regressions.cc
    tests/unit/test_metrics.cc
    tests/unit/test_filter_parse.cc
    tests/unit/test_powerloss.cc
    tests/unit/test_c_api.cc
    src/db/c_api.cc  # also built into libvecdb_c.so; compiled here so the test can link it
    tests/unit/test_settings.cc
    tests/unit/test_maintenance.cc
    tests/unit/test_db_hardening.cc
    tests/unit/test_input_validation.cc
    tests/unit/test_recall_check.cc
  )
  target_compile_definitions(vecdb_tests PRIVATE VECDB_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
  target_link_libraries(vecdb_tests PRIVATE vecdb_core GTest::gtest_main)
  vecdb_set_warnings(vecdb_tests)
  vecdb_set_sanitizers(vecdb_tests)
  include(GoogleTest)
  # Temporary databases go to memory where that exists: the durability tests simulate power loss on
  # top of the file system, so a real fsync adds minutes and no information. kill -9 on a real disk:
  # scripts/crash_loop.sh. A hang fails after five minutes.
  set(VECDB_TEST_TMP "")
  if(EXISTS /dev/shm)
    set(VECDB_TEST_TMP "TMPDIR=/dev/shm")
  endif()
  # These suites share one expensive index: each runs in one process instead of rebuilding it per test.
  set(shared_suites FilterStrategies LocalProbe)
  foreach(suite ${shared_suites})
    add_test(NAME ${suite} COMMAND vecdb_tests --gtest_filter=${suite}.*)
    set_tests_properties(${suite} PROPERTIES TIMEOUT 300 ENVIRONMENT "${VECDB_TEST_TMP}")
  endforeach()
  gtest_discover_tests(vecdb_tests DISCOVERY_TIMEOUT 60 TEST_FILTER "-FilterStrategies.*:LocalProbe.*"
    PROPERTIES TIMEOUT 300 ENVIRONMENT "${VECDB_TEST_TMP}")
endif()

# ---- tools ----
add_executable(bench_filtered tools/bench_filtered.cc)
target_link_libraries(bench_filtered PRIVATE vecdb_core)
target_compile_definitions(bench_filtered PRIVATE
  VECDB_BUILD_INFO="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} ${CMAKE_BUILD_TYPE} ${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")
vecdb_set_warnings(bench_filtered)
vecdb_set_sanitizers(bench_filtered)

add_executable(graph_diag tools/graph_diag.cc)
target_link_libraries(graph_diag PRIVATE vecdb_core)
target_compile_definitions(graph_diag PRIVATE
  VECDB_BUILD_INFO="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} ${CMAKE_BUILD_TYPE}")
vecdb_set_warnings(graph_diag)
vecdb_set_sanitizers(graph_diag)

find_package(Threads REQUIRED)
add_executable(bench_threads tools/bench_threads.cc)
target_link_libraries(bench_threads PRIVATE vecdb_core Threads::Threads)
target_compile_definitions(bench_threads PRIVATE
  VECDB_BUILD_INFO="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} ${CMAKE_BUILD_TYPE}")
vecdb_set_warnings(bench_threads)
vecdb_set_sanitizers(bench_threads)

add_executable(bench_sync tools/bench_sync.cc)
target_link_libraries(bench_sync PRIVATE vecdb_core)
target_compile_definitions(bench_sync PRIVATE
  VECDB_BUILD_INFO="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} ${CMAKE_BUILD_TYPE}")
vecdb_set_warnings(bench_sync)
vecdb_set_sanitizers(bench_sync)

add_executable(bench_planner tools/bench_planner.cc)
target_link_libraries(bench_planner PRIVATE vecdb_core)
vecdb_set_warnings(bench_planner)
vecdb_set_sanitizers(bench_planner)

add_executable(bench_ops tools/bench_ops.cc)
target_link_libraries(bench_ops PRIVATE vecdb_core Threads::Threads)
vecdb_set_warnings(bench_ops)
vecdb_set_sanitizers(bench_ops)

add_executable(gate1 tools/gate1.cc)
target_link_libraries(gate1 PRIVATE vecdb_core)
vecdb_set_warnings(gate1)
vecdb_set_sanitizers(gate1)

add_executable(vecdb tools/vecdb_cli.cc)
target_link_libraries(vecdb PRIVATE vecdb_core)
vecdb_set_warnings(vecdb)
vecdb_set_sanitizers(vecdb)
add_executable(crash_harness tools/crash_harness.cc)
target_link_libraries(crash_harness PRIVATE vecdb_core)
vecdb_set_warnings(crash_harness)
vecdb_set_sanitizers(crash_harness)
add_executable(powerloss_loop tools/powerloss_loop.cc)
target_link_libraries(powerloss_loop PRIVATE vecdb_core)
vecdb_set_warnings(powerloss_loop)
vecdb_set_sanitizers(powerloss_loop)
add_executable(gate2 tools/gate2.cc)
target_link_libraries(gate2 PRIVATE vecdb_core)
vecdb_set_warnings(gate2)
vecdb_set_sanitizers(gate2)
# ---- libFuzzer (opt-in: cmake -DVECDB_FUZZ=ON with clang) ----
if(VECDB_FUZZ)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "VECDB_FUZZ requires clang (-fsanitize=fuzzer)")
  endif()
  add_executable(fuzz_wal_reader tools/fuzz_wal_reader.cc)
  target_link_libraries(fuzz_wal_reader PRIVATE vecdb_core)
  target_compile_options(fuzz_wal_reader PRIVATE -fsanitize=fuzzer,address -g)
  target_link_options(fuzz_wal_reader PRIVATE -fsanitize=fuzzer,address)
endif()
add_executable(paper_search tools/paper_search.cc)
target_link_libraries(paper_search PRIVATE vecdb_core)
vecdb_set_warnings(paper_search)
vecdb_set_sanitizers(paper_search)

if(VECDB_BUILD_TESTS)
  add_test(NAME cli_smoke COMMAND bash ${PROJECT_SOURCE_DIR}/tests/cli/cli_smoke.sh
    $<TARGET_FILE:vecdb> $<TARGET_FILE:paper_search>)
  set_tests_properties(cli_smoke PROPERTIES TIMEOUT 120)
  # A sanitized .so cannot be loaded into a plain python3, so the binding is tested in plain builds.
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_FOUND AND VECDB_SANITIZE STREQUAL "")
    add_test(NAME python_binding COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/python/test_vecdb.py)
    set_tests_properties(python_binding PROPERTIES TIMEOUT 120
      ENVIRONMENT "VECDB_LIB=$<TARGET_FILE:vecdb_c>")
  endif()
endif()

# ---- micro-benchmarks ----
if(VECDB_BUILD_BENCH)
  foreach(bm bm_smoke bm_bitmap bm_distance bm_hnsw bm_wal)
    add_executable(${bm} bench/micro/${bm}.cc)
    target_link_libraries(${bm} PRIVATE vecdb_core benchmark::benchmark_main)
    vecdb_set_warnings(${bm})
  endforeach()
endif()
