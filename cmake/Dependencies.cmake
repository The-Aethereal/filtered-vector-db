# Third-party dependencies, downloaded at configure time (needs internet once; later rebuilds work
# offline with -DFETCHCONTENT_FULLY_DISCONNECTED=ON). SYSTEM: their headers can't trigger our -Werror.
include(FetchContent)

if(VECDB_BUILD_TESTS)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(googletest
    URL      https://github.com/google/googletest/archive/refs/tags/v1.17.0.tar.gz
    URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
    SYSTEM)
  FetchContent_MakeAvailable(googletest)
endif()

if(VECDB_BUILD_BENCH)
  set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
  set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "" FORCE)
  set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
  set(BENCHMARK_ENABLE_WERROR OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(benchmark
    URL      https://github.com/google/benchmark/archive/refs/tags/v1.9.4.tar.gz
    URL_HASH SHA256=b334658edd35efcf06a99d9be21e4e93e092bd5f95074c1673d5c8705d95c104
    SYSTEM)
  FetchContent_MakeAvailable(benchmark)
endif()

# CRoaring (Roaring bitmaps): the three files of its official release, 1.6 MB. The repository would be 300 MB, nearly all of it
# benchmark data. A file that is already there with the right checksum is not downloaded again. See docs/adr/0019.
set(roaring_dir ${CMAKE_BINARY_DIR}/_deps/croaring-5.7.1)
foreach(file_and_hash
    roaring.c=1b9e65363c29215fd25e4dfeb672ce9ace2fcd39b4541f40021cd15dfe1c8867
    roaring.h=79c46356ca7ad2346c385e878c84585ed06eb4369d3bee7aba156f5d5a02b1f6
    roaring.hh=1cda5101031fa0fb3b6aa8b929fdfd4e7db29b708bc14bb33fbccc2b44c4911b)
  string(REPLACE "=" ";" file_and_hash ${file_and_hash})
  list(GET file_and_hash 0 file)
  list(GET file_and_hash 1 hash)
  file(DOWNLOAD https://github.com/RoaringBitmap/CRoaring/releases/download/v5.7.1/${file}
       ${roaring_dir}/roaring/${file} EXPECTED_HASH SHA256=${hash} INACTIVITY_TIMEOUT 30)
endforeach()
add_library(roaring STATIC ${roaring_dir}/roaring/roaring.c)
target_include_directories(roaring SYSTEM PUBLIC ${roaring_dir})
add_library(roaring::roaring ALIAS roaring)
