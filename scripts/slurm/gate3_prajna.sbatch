#!/bin/bash
#SBATCH -J vecdb-gate3
#SBATCH -p a40
#SBATCH --qos=a40
#SBATCH -N 1
#SBATCH -n 1
#SBATCH -c 16
#SBATCH --mem=32G
#SBATCH -t 01:30:00
#SBATCH -o gate3.%j.out
#SBATCH -e gate3.%j.out
# Gate 3 on Prajna: CPU only, works on the node's local disk, copies results back.
# One-time setup on the login node, in the folder you submit from (compute nodes have no internet):
#   git clone https://github.com/The-Aethereal/filtered-vector-db repo
#   python3 -m venv venv && venv/bin/pip install cmake ninja numpy && venv/bin/pip install torch --index-url https://download.pytorch.org/whl/cpu
#   git clone --depth 1 -b v1.17.0 https://github.com/google/googletest deps/googletest
#   git clone --depth 1 -b v1.9.4 https://github.com/google/benchmark deps/benchmark
#   git clone --depth 1 -b v5.7.1 https://github.com/RoaringBitmap/CRoaring deps/roaring
#   sift.tar.gz: the TEXMEX archive (ftp is blocked there: download it elsewhere and copy it over)
# Then: sbatch repo/scripts/slurm/gate3_prajna.sbatch   -> gate3.<job>.out and out/
set -eo pipefail
H=$SLURM_SUBMIT_DIR
W=$(mktemp -d /tmp/vecdb-gate3-$USER.XXXX); trap 'rm -rf "$W"' EXIT
G=$(echo /lustre-flash/apps/spack/opt/spack/*/gcc-15.1.0-*)
export CC=$G/bin/gcc CXX=$G/bin/g++ LDFLAGS="-Wl,-rpath,$G/lib64" LD_LIBRARY_PATH="$G/lib64" PATH=$H/venv/bin:$PATH
export DATA_DIR=$W/data SIFT_URL=file://$H/sift.tar.gz OMP_NUM_THREADS=$SLURM_CPUS_PER_TASK TMPDIR=$W CMAKE_BUILD_PARALLEL_LEVEL=$SLURM_CPUS_PER_TASK
hostname; date; lscpu | grep "Model name"; $CXX --version | head -1
git clone -q "$H/repo" "$W/repo"; cd "$W/repo"; git log --oneline -1
D=$H/deps  # compute nodes have no internet: point CMake at the pinned sources fetched on the login node
cp -r $D $W/deps
cmake --preset release -DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=$W/deps/googletest -DFETCHCONTENT_SOURCE_DIR_BENCHMARK=$W/deps/benchmark -DFETCHCONTENT_SOURCE_DIR_ROARING=$W/deps/roaring > $W/cfg.log 2>&1 || { tail -20 $W/cfg.log; exit 1; }
t=$SECONDS; ./scripts/fetch_sift.sh; echo "TIME fetch $((SECONDS-t))s"
t=$SECONDS; ./scripts/make_derived.sh sift100k; echo "TIME derived $((SECONDS-t))s"
rc=0; t=$SECONDS; ./scripts/reproduce.sh || rc=$?; echo "TIME reproduce $((SECONDS-t))s rc=$rc"
mkdir -p $H/out && cp -r results/repro/* $H/out/ || true
t=$SECONDS; ctest --preset release -j 8 > $W/ctest.log 2>&1 || true; grep -E "tests passed|Failed" $W/ctest.log | tail -5; echo "TIME ctest $((SECONDS-t))s"
echo "GATE3 rc=$rc"; exit $rc
