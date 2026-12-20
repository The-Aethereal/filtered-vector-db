# Day 1

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

## Day 1 · A — Repo, Modern CMake, CRoaring and CI

**Learn.** Modern CMake. CMake turns your source files into programs. You don’t write
compiler commands; you describe targets (a library, a test program) and what each one
needs, and CMake writes the commands for you. In “modern” CMake every setting hangs
off a target: target_link_libraries(x PUBLIC y) means “x uses y, and anything that
uses x gets y too”, while PRIVATE keeps y to x alone. Presets ( CMakePresets.json ) save
named setups like debug or release, so nobody has to type long flag lists. FetchContent
downloads libraries such as GoogleTest. That needs internet, so run the first configure on
the login node.
GoogleTest. You write small functions that check your code, such as EXPECT_EQ(a, b) .
ctest runs all of them and tells you which failed.
GitHub Actions (CI). A small file in the repo tells GitHub to build and test every push on a
clean Linux machine. A bug that only appears with GCC, or only with Clang, shows up
straight away instead of on someone else’s laptop.
Enough for today: you can add a target, link a library to it and get one test passing in CI.
Read: An Introduction to Modern CMake; CMake presets docs; GoogleTest Primer;
GitHub Actions C++ quickstart.

**Build.** Repo skeleton; CMakeLists.txt with vecdb_core library + test target; presets
debug / release / asan; FetchContent for GoogleTest + Google Benchmark; CRoaring
amalgamation as its own C target (no -Werror , SYSTEM includes); -Wall -Wextra Wpedantic -Werror on project code; .clang-format ; ci.yml (Ubuntu GCC + Ubuntu
Clang, release + asan).

**Tasks.**
Create the repo and folder layout: src/ , include/vecdb/ , tests/unit/ , cmake/ ,
third_party/roaring/ , .github/workflows/ ; .gitignore (build dirs, data/ ) and
.clang-format

Write the top-level CMakeLists.txt : vecdb_core library target and one test
executable; -Wall -Wextra -Wpedantic -Werror on project code (in
cmake/Warnings.cmake )
Add CMakePresets.json with debug, release and asan
Pull in GoogleTest and Google Benchmark with FetchContent; run the first configure
on the login node (it needs internet)



Vendor CRoaring ( roaring.c , roaring.h , roaring.hh ) as its own C target; no Werror on it; expose headers as SYSTEM so its warnings can’t break your build
Write one trivial test and hook it into ctest with gtest_discover_tests
Add .github/workflows/ci.yml : Ubuntu GCC + Ubuntu Clang, each with release +
asan
Prove the offline rebuild works: on a compute node, rebuild with
FETCHCONTENT_FULLY_DISCONNECTED=ON


**Done when.** cmake --preset release && cmake --build --preset release && ctest
--preset release is green on the cluster and in CI; after the first configure on the login
node, a rebuild on a compute node works with FETCHCONTENT_FULLY_DISCONNECTED=ON .

## Day 1 · B — Cluster, SLURM and the fvecs reader

**Learn.** The cluster is where everything runs. Your laptops are only windows into it.
SSH, VS Code Remote-SSH and tmux. Remote-SSH lets you edit files on the cluster as if
they were on your laptop. tmux keeps a terminal alive on the cluster when your Wi-Fi
drops: start a long job inside tmux, detach, and come back to it later.
SLURM is the cluster’s queue manager. You don’t just run heavy programs; you ask SLURM
for a machine. srun --pty bash gives you an interactive shell on a compute node.
sbatch job.sh submits a job that runs while you’re away. --exclusive reserves a whole
node so nobody else’s work skews your timings, but you may wait longer in the queue.
module load switches compiler versions.
fvecs / ivecs is the very simple file format of the SIFT dataset. For each vector there is a 4byte integer giving the dimension, then that many 4-byte floats (fvecs) or integers
(ivecs). There are no headers and no compression, so a few lines of C++ can read it.
Enough for today: you can log in, get a compute node, submit a batch job and read one
vector by hand. Read: your institute’s cluster docs; SLURM Quick Start; TEXMEX corpus
page.

**Build.** scripts/env_report.sh (lscpu, compilers, perf_event_paranoid, local disk, GPU,
compute-node internet); ask admins which partition to use for CPU benchmarks; submit a
tiny --exclusive test job and note how long it queued; download SIFT1M + GIST1M to
scratch; io/vecs.h fvecs/ivecs reader + test.

**Tasks.**
Set up access for both of you: SSH keys and ~/.ssh/config entries; check VS Code
Remote-SSH and tmux work



Write scripts/env_report.sh and run it on a compute node: CPU model and SIMD
flags ( lscpu : avx2, avx512f, fma); gcc, clang and cmake versions;
perf_event_paranoid value; local disk ( df -hT /tmp $HOME ) and GPU ( nvidiasmi ); does a compute node have internet? ( curl -I https://github.com )

Ask the admins which partition to use for CPU-only benchmarks (and whether perf is
allowed)
Submit a tiny --exclusive sbatch job and write down how long it queued
Download SIFT1M and GIST1M to cluster scratch; symlink data/ to it
Write io/vecs.h (fvecs/ivecs reader) with a unit test: loads 1,000,000 × 128 base
vectors and 10,000 × 128 queries; the first vector matches what NumPy reads from
the same file
Put the env report, the partition and the queue time in docs/cluster.md

**Done when.** docs/cluster.md holds the env report, the agreed benchmark partition and
the measured --exclusive queue time; the reader loads 1,000,000 × 128 base and 10,000
× 128 queries; the first vector matches a NumPy read.

## Day 1 · ↔ — House rules

**Learn.** Nothing to read. The goal is to agree on house rules before any real code, so you
never argue about style in a PR. Status / Result<T> is how functions report failure in
this project. A function returns either a value or a Status saying what went wrong (for
example AlreadyExists or Corruption ). The caller has to check it, so errors can’t be
silently ignored.

**Build.** 20-min call: Status / Result<T>, naming, branch and review rules (above), PR size;
duplicate VecId → AlreadyExists ; Remove of an unknown or already-deleted VecId →
NotFound .

**Tasks.**
20-minute call, then write CONTRIBUTING.md covering: how errors are returned
(Status / Result<T>); naming conventions; branch and review rules (shared headers
need the other’s approval; other PRs merge on green CI and get reviewed next
session); PR size under ~400 lines; inserting a VecId that already exists returns
AlreadyExists (no silent overwrite); removing a VecId that doesn’t exist (or is
already deleted) returns NotFound , checked before anything is logged

**Done when.** Conventions written in CONTRIBUTING.md .



Modern C++ quick reference (read before Day 2)
Three modern C++ patterns appear in every header:

• Result<T> via std::variant<T, Status> (C++17). Replaces exceptions for
expected errors such as a corrupt file. Check std::holds_alternative<Status>(r)
before std::get<T>(std::move(r)) . std::variant needs a movable type, so a nonmovable object (such as HnswIndex , whose visited pool may hold a std::mutex ) is
returned as Result<std::unique_ptr<HnswIndex>> .

• std::span<const T> (C++20). A non-owning pointer + length view over contiguous
memory (a std::vector , a raw array, an aligned buffer). Pass vectors and byte slices
as std::span to avoid copies.

• std::shared_ptr<const T> AST nodes (C++11). Used inside FilterExpr ( And , Or ,
Not ) so filter trees are immutable and cheap to copy. std::unique_ptr would make
FilterExpr move-only.

Binary serialization: serialize every field one by one in explicit little-endian order; never
memcpy a C++ struct (padding bytes, endianness).
