// Randomized robustness tests for WalReader (docs/wal_format.md §5). Deterministic seeds.
// Iteration counts: kWals base WALs; set VECDB_FUZZ_SCALE=<n> to multiply them (default 1).
#include <gtest/gtest.h>
#include <stdlib.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "storage/posix_env.h"
#include "storage/wal.h"

using namespace vecdb;
namespace fs = std::filesystem;

namespace {

constexpr int kWals = 40;         // random WAL files per test, before scaling
constexpr int kTruncPerWal = 25;  // random cut points per WAL
constexpr int kFlipPerWal = 40;   // random bit flips per WAL
constexpr int kGarbagePerWal = 10;
constexpr int kZeroExtPerWal = 10;
constexpr size_t kHeaderBytes = 28;

int Scale() {
  const char* s = getenv("VECDB_FUZZ_SCALE");
  const int v = s ? atoi(s) : 1;
  return v > 0 ? v : 1;
}

class WalFuzzTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (fs::temp_directory_path() / "vecdb_walfuzz_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    dir_ = tmpl;
    env_ = NewPosixEnv();
  }
  void TearDown() override { fs::remove_all(dir_); }

  // Portable deterministic helpers (std distributions differ across standard libraries).
  static uint64_t Below(std::mt19937_64& g, uint64_t n) { return g() % n; }

  struct Wal {
    uint32_t dim;
    uint64_t first_lsn;
    std::vector<WalRecord> recs;
    std::vector<char> bytes;
    std::vector<size_t> off;  // start of each record; off.back() == bytes.size()
  };

  Wal MakeWal(std::mt19937_64& g) {
    Wal w;
    w.dim = static_cast<uint32_t>(1 + Below(g, 64));
    w.first_lsn = 1 + Below(g, 1000);
    const size_t n = 1 + Below(g, 200);
    for (size_t i = 0; i < n; ++i) {
      WalRecord r;
      r.lsn = w.first_lsn + i;
      r.id = g() % 100000;
      if (Below(g, 4) == 0) {
        r.type = RecType::Delete;
      } else {
        r.type = RecType::Insert;
        for (uint32_t d = 0; d < w.dim; ++d)
          r.vec.push_back(static_cast<float>(static_cast<int64_t>(Below(g, 20001)) - 10000) / 7.0f);
        const uint64_t na = Below(g, kMaxAttrs + 1);
        std::vector<uint16_t> ids(kMaxAttrs);
        for (uint16_t a = 0; a < kMaxAttrs; ++a) ids[a] = a;
        for (uint64_t a = 0; a < na; ++a) {  // partial shuffle -> pick na distinct ids
          std::swap(ids[a], ids[a + Below(g, kMaxAttrs - a)]);
        }
        std::sort(ids.begin(), ids.begin() + static_cast<long>(na));
        for (uint64_t a = 0; a < na; ++a) r.attrs.push_back({ids[a], static_cast<uint32_t>(g())});
      }
      w.recs.push_back(std::move(r));
    }
    const std::string path = dir_ + "/" + wal_segment_name(w.first_lsn);
    auto wr = WalWriter::Create(env_.get(), path, w.dim, w.first_lsn, SyncPolicy::None);
    EXPECT_FALSE(is_error(wr));
    auto& writer = *std::get<std::unique_ptr<WalWriter>>(wr);
    for (const auto& r : w.recs) EXPECT_TRUE(writer.Append(r).ok());
    EXPECT_TRUE(writer.Sync().ok());
    w.bytes = ReadAll(path);
    size_t o = kHeaderBytes;
    while (o + 9 <= w.bytes.size()) {
      w.off.push_back(o);
      uint32_t len;
      std::memcpy(&len, w.bytes.data() + o, 4);  // test host is little-endian
      o += 9 + len;
    }
    w.off.push_back(w.bytes.size());
    EXPECT_EQ(w.off.size(), n + 1);
    return w;
  }

  static std::vector<char> ReadAll(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
  }

  std::string Path() const { return dir_ + "/fuzz.log"; }

  void Put(const std::vector<char>& b) {
    std::ofstream f(Path(), std::ios::binary | std::ios::trunc);
    f.write(b.data(), static_cast<std::streamsize>(b.size()));
  }

  Result<std::unique_ptr<WalReader>> Open(const Wal& w) {
    return WalReader::Open(env_.get(), Path(), w.dim);
  }

  static bool Same(const WalRecord& a, const WalRecord& b) {
    if (a.type != b.type || a.lsn != b.lsn || a.id != b.id || a.vec != b.vec ||
        a.attrs.size() != b.attrs.size())
      return false;
    for (size_t i = 0; i < a.attrs.size(); ++i)
      if (a.attrs[i].attr != b.attrs[i].attr || a.attrs[i].value != b.attrs[i].value) return false;
    return true;
  }

  // Drains the reader; true iff it yields exactly recs[0..count) in order.
  static bool DrainIsPrefix(WalReader& rd, const Wal& w, size_t count) {
    size_t n = 0;
    while (auto rec = rd.Next()) {
      if (n >= count || !Same(*rec, w.recs[n])) return false;
      ++n;
    }
    return n == count;
  }

  std::string dir_;
  std::unique_ptr<Env> env_;
};

}  // namespace

TEST_F(WalFuzzTest, TruncationAnywhereYieldsExactCompletePrefix) {
  for (int wi = 0; wi < kWals * Scale(); ++wi) {
    std::mt19937_64 g(0x7701 + static_cast<uint64_t>(wi));
    const Wal w = MakeWal(g);
    for (int it = 0; it < kTruncPerWal; ++it) {
      // Mix of uniform cuts, cuts at record boundaries, and cuts inside the header.
      size_t cut;
      switch (Below(g, 4)) {
        case 0:
          cut = w.off[Below(g, w.off.size())];
          break;
        case 1:
          cut = Below(g, kHeaderBytes + 1);
          break;
        default:
          cut = Below(g, w.bytes.size() + 1);
      }
      Put(std::vector<char>(w.bytes.begin(), w.bytes.begin() + static_cast<long>(cut)));
      auto r = Open(w);
      const std::string ctx = "wal " + std::to_string(wi) + " cut " + std::to_string(cut);
      ASSERT_FALSE(is_error(r)) << ctx << ": " << std::get<Status>(r).ToString();
      auto& rd = *std::get<std::unique_ptr<WalReader>>(r);
      size_t complete = 0;
      while (complete < w.recs.size() && w.off[complete + 1] <= cut) ++complete;
      ASSERT_NE(rd.state(), TailState::Corruption) << ctx;
      if (cut < kHeaderBytes) {
        // wal_format.md §5: an empty file has nothing to truncate (Clean); 1–27 bytes = torn
        // header.
        EXPECT_EQ(rd.state(), cut == 0 ? TailState::Clean : TailState::TornTail) << ctx;
        EXPECT_EQ(rd.valid_bytes(), 0u) << ctx;
        EXPECT_FALSE(rd.Next().has_value()) << ctx;
        continue;
      }
      EXPECT_EQ(rd.state(), w.off[complete] == cut ? TailState::Clean : TailState::TornTail) << ctx;
      EXPECT_EQ(rd.valid_bytes(), w.off[complete]) << ctx;
      EXPECT_TRUE(DrainIsPrefix(rd, w, complete)) << ctx;
    }
  }
}

TEST_F(WalFuzzTest, BitFlipInNonFinalRecordIsCorruptionAndFinalRecordNeverReturnsWrongData) {
  for (int wi = 0; wi < kWals * Scale(); ++wi) {
    std::mt19937_64 g(0x7702 + static_cast<uint64_t>(wi));
    const Wal w = MakeWal(g);
    const size_t n = w.recs.size();
    for (int it = 0; it < kFlipPerWal; ++it) {
      // Alternate between a non-final record (if any) and the final one.
      const bool final_rec = n == 1 || (it % 4 == 3);
      const size_t ri = final_rec ? n - 1 : Below(g, n - 1);
      const size_t pos = w.off[ri] + Below(g, w.off[ri + 1] - w.off[ri]);
      auto b = w.bytes;
      b[pos] = static_cast<char>(static_cast<unsigned char>(b[pos]) ^ (1u << Below(g, 8)));
      Put(b);
      auto r = Open(w);
      const std::string ctx = "wal " + std::to_string(wi) + " rec " + std::to_string(ri) +
                              " byte " + std::to_string(pos);
      if (!final_rec) {
        EXPECT_TRUE(is_error(r) && std::get<Status>(r).code() == Status::Code::kCorruption) << ctx;
        continue;
      }
      if (is_error(r)) {
        EXPECT_EQ(std::get<Status>(r).code(), Status::Code::kCorruption) << ctx;
        continue;
      }
      auto& rd = *std::get<std::unique_ptr<WalReader>>(r);
      EXPECT_EQ(rd.state(), TailState::TornTail) << ctx;
      EXPECT_EQ(rd.valid_bytes(), w.off[n - 1]) << ctx;
      EXPECT_TRUE(DrainIsPrefix(rd, w, n - 1)) << ctx;  // flipped record dropped, nothing wrong
    }
  }
}

TEST_F(WalFuzzTest, GarbageAfterCleanFileIsNeverAcceptedAsRecords) {
  for (int wi = 0; wi < kWals * Scale(); ++wi) {
    std::mt19937_64 g(0x7703 + static_cast<uint64_t>(wi));
    const Wal w = MakeWal(g);
    const size_t n = w.recs.size();
    const uint64_t limit = 9 + wal_max_record_bytes(w.dim);
    for (int it = 0; it < kGarbagePerWal; ++it) {
      // Sizes from 1 byte up to well beyond one maximal record.
      const size_t len = 1 + Below(g, 2 * limit);
      std::vector<char> garbage(len);
      for (auto& c : garbage) c = static_cast<char>(g());
      size_t nz_extent = 0;  // index just past the last non-zero byte
      for (size_t i = 0; i < len; ++i)
        if (garbage[i] != 0) nz_extent = i + 1;
      auto b = w.bytes;
      b.insert(b.end(), garbage.begin(), garbage.end());
      Put(b);
      auto r = Open(w);
      const std::string ctx = "wal " + std::to_string(wi) + " garbage " + std::to_string(len);
      if (nz_extent > limit) {  // more than one partial record: must be refused
        EXPECT_TRUE(is_error(r) && std::get<Status>(r).code() == Status::Code::kCorruption) << ctx;
        continue;
      }
      if (is_error(r)) {
        EXPECT_EQ(std::get<Status>(r).code(), Status::Code::kCorruption) << ctx;
        continue;
      }
      // Short garbage is indistinguishable from a torn tail: accepted, but no extra records.
      auto& rd = *std::get<std::unique_ptr<WalReader>>(r);
      EXPECT_NE(rd.state(), TailState::Corruption) << ctx;
      EXPECT_EQ(rd.valid_bytes(), w.bytes.size()) << ctx;
      EXPECT_TRUE(DrainIsPrefix(rd, w, n)) << ctx;
    }
  }
}

TEST_F(WalFuzzTest, ZeroExtensionKeepsAllRecords) {
  for (int wi = 0; wi < kWals * Scale(); ++wi) {
    std::mt19937_64 g(0x7704 + static_cast<uint64_t>(wi));
    const Wal w = MakeWal(g);
    for (int it = 0; it < kZeroExtPerWal; ++it) {
      const size_t k = 1 + Below(g, it % 2 == 0 ? 64 : 16384);
      auto b = w.bytes;
      b.insert(b.end(), k, '\0');
      Put(b);
      auto r = Open(w);
      const std::string ctx = "wal " + std::to_string(wi) + " zeros " + std::to_string(k);
      ASSERT_FALSE(is_error(r)) << ctx << ": " << std::get<Status>(r).ToString();
      auto& rd = *std::get<std::unique_ptr<WalReader>>(r);
      EXPECT_NE(rd.state(), TailState::Corruption) << ctx;
      EXPECT_EQ(rd.valid_bytes(), w.bytes.size()) << ctx;
      EXPECT_TRUE(DrainIsPrefix(rd, w, w.recs.size())) << ctx;
    }
  }
}
