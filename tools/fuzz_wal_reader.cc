// libFuzzer entry point for WalReader::Open (build with -DVECDB_FUZZ=ON and clang).
// Input = a whole segment file. dim is taken from the header's dim field when plausible so the
// fuzzer can get past the dim check. Invariants: Open never crashes; on success the records
// have consecutive LSNs and match first_lsn()/last_lsn()/valid_bytes().
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include "storage/posix_env.h"
#include "storage/wal.h"

namespace {
[[noreturn]] void Fail(const char* msg) {
  std::fprintf(stderr, "invariant violated: %s\n", msg);
  std::abort();
}
}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  using namespace vecdb;
  static const std::unique_ptr<Env> env = NewPosixEnv();
  static const std::string path = "/tmp/vecdb_fuzz_wal_" + std::to_string(getpid()) + ".log";

  uint32_t dim = 4;
  if (size >= 16) {
    std::memcpy(&dim, data + 12, 4);  // little-endian host
    if (dim == 0 || dim > 4096) dim = 4;
  }
  if (FILE* f = std::fopen(path.c_str(), "wb")) {
    if (size) std::fwrite(data, 1, size, f);
    std::fclose(f);
  } else {
    return 0;
  }

  auto r = WalReader::Open(env.get(), path, dim);
  if (is_error(r)) return 0;
  auto& rd = *std::get<std::unique_ptr<WalReader>>(r);
  if (rd.state() == TailState::Corruption) Fail("Open succeeded with state Corruption");
  if (rd.valid_bytes() > size) Fail("valid_bytes beyond file");
  uint64_t n = 0, expect_lsn = rd.first_lsn();
  while (auto rec = rd.Next()) {
    if (rec->lsn != expect_lsn) Fail("non-consecutive LSN");
    ++expect_lsn;
    ++n;
  }
  if (n && rd.last_lsn() != rd.first_lsn() + n - 1) Fail("last_lsn mismatch");
  return 0;
}
