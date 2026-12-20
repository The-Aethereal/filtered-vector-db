# Third-party dependencies, downloaded at configure time (needs internet once; later rebuilds work
# offline with -DFETCHCONTENT_FULLY_DISCONNECTED=ON). SYSTEM: their headers can't trigger our -Werror.
include(FetchContent)

if(VECDB_BUILD_TESTS)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.17.0
    GIT_SHALLOW    TRUE
    SYSTEM)
  FetchContent_MakeAvailable(googletest)
endif()

if(VECDB_BUILD_BENCH)
  set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
  set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "" FORCE)
  set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
  set(BENCHMARK_ENABLE_WERROR OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(benchmark
    GIT_REPOSITORY https://github.com/google/benchmark.git
    GIT_TAG        v1.9.4
    GIT_SHALLOW    TRUE
    SYSTEM)
  FetchContent_MakeAvailable(benchmark)
endif()

# CRoaring (Roaring bitmaps). Fetched instead of vendoring the amalgamation: see docs/adr/0004.
set(ENABLE_ROARING_TESTS OFF CACHE BOOL "" FORCE)
set(ENABLE_ROARING_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(ROARING_USE_CPM OFF CACHE BOOL "" FORCE)
set(ROARING_BUILD_STATIC ON CACHE BOOL "" FORCE)
FetchContent_Declare(roaring
  GIT_REPOSITORY https://github.com/RoaringBitmap/CRoaring.git
  GIT_TAG        v5.7.1
  GIT_SHALLOW    TRUE
  SYSTEM)
FetchContent_MakeAvailable(roaring)
if(NOT TARGET roaring::roaring)
  add_library(roaring::roaring ALIAS roaring)
endif()
