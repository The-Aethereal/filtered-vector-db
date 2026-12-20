cmake_minimum_required(VERSION 3.25)
project(vecdb VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(VECDB_BUILD_TESTS "Build unit tests" ON)
option(VECDB_BUILD_BENCH "Build Google Benchmark micro-benchmarks" ON)
set(VECDB_SANITIZE "" CACHE STRING "Sanitizer: '', 'address' (ASan+UBSan) or 'thread' (TSan)")

include(cmake/Warnings.cmake)
include(cmake/Sanitizers.cmake)
include(cmake/Dependencies.cmake)   # GoogleTest, Google Benchmark, CRoaring (FetchContent)

# ---- core library (grows module by module: core, distance, index, meta, storage, query, db) ----
add_library(vecdb_core
  src/core/version.cc
)
target_include_directories(vecdb_core
  PUBLIC  ${PROJECT_SOURCE_DIR}/include
  PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(vecdb_core PUBLIC roaring::roaring)
vecdb_set_warnings(vecdb_core)
vecdb_set_sanitizers(vecdb_core)

# ---- tests ----
if(VECDB_BUILD_TESTS)
  enable_testing()
  add_executable(vecdb_tests
    tests/unit/test_smoke.cc
    tests/unit/test_vecs.cc
  )
  target_include_directories(vecdb_tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
  target_compile_definitions(vecdb_tests PRIVATE VECDB_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
  target_link_libraries(vecdb_tests PRIVATE vecdb_core GTest::gtest_main)
  vecdb_set_warnings(vecdb_tests)
  vecdb_set_sanitizers(vecdb_tests)
  include(GoogleTest)
  gtest_discover_tests(vecdb_tests DISCOVERY_TIMEOUT 30)
endif()

# ---- micro-benchmarks ----
if(VECDB_BUILD_BENCH)
  add_executable(bm_smoke bench/micro/bm_smoke.cc)
  target_link_libraries(bm_smoke PRIVATE vecdb_core benchmark::benchmark_main)
  vecdb_set_warnings(bm_smoke)
endif()
