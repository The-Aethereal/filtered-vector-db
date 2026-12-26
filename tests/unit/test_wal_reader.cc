// WalReader + ReplayWal: the reader rule (docs/wal_format.md §5). Day 6 Done-when tests.
#include <gtest/gtest.h>
#include <stdlib.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <tuple>
#include <vector>

#include "storage/crc32c.h"
#include "storage/posix_env.h"
#include "storage/wal.h"

using namespace vecdb;
namespace fs = std::filesystem;

namespace {

constexpr uint32_t kDim = 4;

class WalReaderTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (fs::temp_directory_path() / "vecdb_walr_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    dir_ = tmpl;
    env_ = NewPosixEnv();
  }
  void TearDown() override { fs::remove_all(dir_); }

  WalRecord Rec(uint64_t lsn) const {
    WalRecord r;
    r.lsn = lsn;
    r.id = 1000 + lsn;
    if (lsn % 3 == 0) {
      r.type = RecType::Delete;
    } else {
      r.type = RecType::Insert;
      for (uint32_t d = 0; d < kDim; ++d) r.vec.push_back(static_cast<float>(lsn) + 0.25f * d);
      for (uint16_t a = 0; a < lsn % 4; ++a) r.attrs.push_back({a, static_cast<uint32_t>(lsn * a)});
    }
    return r;
  }

  // Writes records first..last into dir_/wal-<first>.log; returns its path.
  std::string Write(uint64_t first, uint64_t last) {
    const std::string path = dir_ + "/" + wal_segment_name(first);
    auto w = WalWriter::Create(env_.get(), path, kDim, first, SyncPolicy::None);
    EXPECT_FALSE(is_error(w));
    auto& wr = *std::get<std::unique_ptr<WalWriter>>(w);
    for (uint64_t l = first; l <= last; ++l) EXPECT_TRUE(wr.Append(Rec(l)).ok());
    EXPECT_TRUE(wr.Sync().ok());
    return path;
  }

  static std::vector<char> Bytes(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
  }
  static void Put(const std::string& p, const std::vector<char>& b) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(b.data(), static_cast<std::streamsize>(b.size()));
  }
  // Start offset of every record, then the file size.
  static std::vector<size_t> Offsets(const std::vector<char>& b) {
    std::vector<size_t> o;
    size_t off = 28;
    while (off + 9 <= b.size()) {
      o.push_back(off);
      uint32_t len;
      std::memcpy(&len, b.data() + off, 4);  // test host is little-endian (x86/ARM)
      off += 9 + len;
    }
    o.push_back(b.size());
    return o;
  }

  Result<std::unique_ptr<WalReader>> Open(const std::string& p) {
    return WalReader::Open(env_.get(), p, kDim);
  }
  static Status::Code Code(const Result<std::unique_ptr<WalReader>>& r) {
    return is_error(r) ? std::get<Status>(r).code() : Status::Code::kOk;
  }
  static size_t Drain(WalReader& r, uint64_t first) {
    size_t n = 0;
    while (auto rec = r.Next()) {
      EXPECT_EQ(rec->lsn, first + n);
      ++n;
    }
    return n;
  }

  std::string dir_;
  std::unique_ptr<Env> env_;
};

}  // namespace

TEST_F(WalReaderTest, CleanRoundTripDecodesEveryField) {
  const std::string p = Write(1, 50);
  auto r = Open(p);
  ASSERT_FALSE(is_error(r)) << std::get<Status>(r).ToString();
  auto& rd = *std::get<std::unique_ptr<WalReader>>(r);
  EXPECT_EQ(rd.state(), TailState::Clean);
  EXPECT_EQ(rd.valid_bytes(), Bytes(p).size());
  EXPECT_EQ(rd.first_lsn(), 1u);
  EXPECT_EQ(rd.last_lsn(), 50u);
  for (uint64_t l = 1; l <= 50; ++l) {
    auto rec = rd.Next();
    ASSERT_TRUE(rec.has_value());
    const WalRecord want = Rec(l);
    EXPECT_EQ(rec->type, want.type);
    EXPECT_EQ(rec->lsn, want.lsn);
    EXPECT_EQ(rec->id, want.id);
    EXPECT_EQ(rec->vec, want.vec);
    ASSERT_EQ(rec->attrs.size(), want.attrs.size());
    for (size_t i = 0; i < want.attrs.size(); ++i) {
      EXPECT_EQ(rec->attrs[i].attr, want.attrs[i].attr);
      EXPECT_EQ(rec->attrs[i].value, want.attrs[i].value);
    }
  }
  EXPECT_FALSE(rd.Next().has_value());
}

TEST_F(WalReaderTest, TruncationAtEveryOffsetOfLastThreeRecordsRecoversCompletePrefix) {
  const std::string p = Write(1, 50);
  const auto full = Bytes(p);
  const auto off = Offsets(full);
  ASSERT_EQ(off.size(), 51u);
  for (size_t cut = off[47]; cut < full.size(); ++cut) {
    Put(p, std::vector<char>(full.begin(), full.begin() + static_cast<long>(cut)));
    auto r = Open(p);
    ASSERT_FALSE(is_error(r)) << "cut " << cut << ": " << std::get<Status>(r).ToString();
    auto& rd = *std::get<std::unique_ptr<WalReader>>(r);
    size_t complete = 0;
    while (complete < 50 && off[complete + 1] <= cut) ++complete;
    const bool boundary = off[complete] == cut;
    EXPECT_EQ(rd.state(), boundary ? TailState::Clean : TailState::TornTail) << "cut " << cut;
    EXPECT_EQ(rd.valid_bytes(), off[complete]) << "cut " << cut;
    EXPECT_EQ(Drain(rd, 1), complete) << "cut " << cut;
  }
}

TEST_F(WalReaderTest, AnyFlippedBitInRecord5PayloadLenIsCorruption) {
  const std::string p = Write(1, 50);
  const auto full = Bytes(p);
  const size_t at = Offsets(full)[4];  // record 5
  for (int bit = 0; bit < 32; ++bit) {
    auto b = full;
    b[at + static_cast<size_t>(bit / 8)] ^= static_cast<char>(1 << (bit % 8));
    Put(p, b);
    EXPECT_EQ(Code(Open(p)), Status::Code::kCorruption) << "bit " << bit;
  }
}

TEST_F(WalReaderTest, AnyFlippedBitInSecondToLastPayloadLenIsCorruption) {
  // The high bits make it look as if the record runs past EOF; the scan for a later valid record
  // (record 50) must still catch it.
  const std::string p = Write(1, 50);
  const auto full = Bytes(p);
  const size_t at = Offsets(full)[48];  // record 49
  for (int bit = 0; bit < 32; ++bit) {
    auto b = full;
    b[at + static_cast<size_t>(bit / 8)] ^= static_cast<char>(1 << (bit % 8));
    Put(p, b);
    EXPECT_EQ(Code(Open(p)), Status::Code::kCorruption) << "bit " << bit;
  }
}

TEST_F(WalReaderTest, BadLastRecordFollowedOnlyByZerosIsTornTail) {
  const std::string p = Write(1, 50);
  auto b = Bytes(p);
  const auto off = Offsets(b);
  b[off[49] + 12] ^= 0x40;           // payload byte of record 50 -> bad CRC
  b.insert(b.end(), 4096, char{0});  // file extended but never written (a whole page)
  Put(p, b);
  auto r = Open(p);
  ASSERT_FALSE(is_error(r)) << std::get<Status>(r).ToString();
  auto& rd = *std::get<std::unique_ptr<WalReader>>(r);
  EXPECT_EQ(rd.state(), TailState::TornTail);
  EXPECT_EQ(rd.valid_bytes(), off[49]);
  EXPECT_EQ(Drain(rd, 1), 49u);
}

TEST_F(WalReaderTest, BadRecordFollowedByValidRecordIsCorruption) {
  const std::string p = Write(1, 50);
  auto b = Bytes(p);
  b[Offsets(b)[47] + 12] ^= 0x01;  // record 48's payload; records 49, 50 follow
  Put(p, b);
  EXPECT_EQ(Code(Open(p)), Status::Code::kCorruption);
}

TEST_F(WalReaderTest, CrcValidRecordWithWrongLsnIsCorruptionEvenAtEof) {
  // Rewrite the header to first_lsn = 2 (with a correct header CRC): record 1 is then CRC-valid
  // but out of sequence. A crash can't produce that, so it is never a torn tail.
  const std::string p = Write(1, 1);
  auto b = Bytes(p);
  b[16] = 2;
  const uint32_t crc = crc32c(std::as_bytes(std::span<const char>(b.data(), 24)));
  for (int i = 0; i < 4; ++i) b[24 + static_cast<size_t>(i)] = static_cast<char>(crc >> (8 * i));
  Put(p, b);
  EXPECT_EQ(Code(Open(p)), Status::Code::kCorruption);
}

TEST_F(WalReaderTest, HeaderProblems) {
  const std::string p = Write(1, 3);
  const auto full = Bytes(p);
  EXPECT_EQ(Code(WalReader::Open(env_.get(), p, kDim + 1)), Status::Code::kInvalidArgument);
  auto b = full;
  b[0] = 'X';
  Put(p, b);
  EXPECT_EQ(Code(Open(p)), Status::Code::kCorruption);  // bad magic
  b = full;
  b[20] ^= 1;
  Put(p, b);
  EXPECT_EQ(Code(Open(p)), Status::Code::kCorruption);  // bad header CRC
  // A torn header (crash while creating the segment): empty segment, torn tail.
  Put(p, std::vector<char>(full.begin(), full.begin() + 10));
  auto r = Open(p);
  ASSERT_FALSE(is_error(r));
  EXPECT_EQ(std::get<std::unique_ptr<WalReader>>(r)->state(), TailState::TornTail);
  EXPECT_EQ(std::get<std::unique_ptr<WalReader>>(r)->valid_bytes(), 0u);
}

TEST_F(WalReaderTest, HeaderVersions) {
  const std::string p = Write(1, 1);  // no metric given: version 1
  const auto full = Bytes(p);
  auto r1 = Open(p);
  ASSERT_FALSE(is_error(r1));
  EXPECT_FALSE(std::get<std::unique_ptr<WalReader>>(r1)->metric().has_value());
  // Version / metric halves with a correct CRC: {1, nonzero} and {3, 0} are unknown.
  for (auto [version, metric, ok] : {std::tuple{1, 1, false}, {3, 0, false}, {2, 1, true}}) {
    auto b = full;
    b[8] = static_cast<char>(version);
    b[10] = static_cast<char>(metric);
    const uint32_t crc = crc32c(std::as_bytes(std::span<const char>(b.data(), 24)));
    for (int i = 0; i < 4; ++i) b[24 + static_cast<size_t>(i)] = static_cast<char>(crc >> (8 * i));
    Put(p, b);
    EXPECT_EQ(Code(Open(p)), ok ? Status::Code::kOk : Status::Code::kCorruption)
        << version << "/" << metric;
  }
}

// Every cut and every flipped bit of a version 3 header: a short header is an empty torn segment, a
// damaged one is never accepted as a segment with other contents.
TEST_F(WalReaderTest, Version3HeaderCutsAndFlips) {
  const std::string p = dir_ + "/" + wal_segment_name(1);
  {
    auto w = WalWriter::Create(env_.get(), p, kDim, 1, SyncPolicy::None, uint16_t{2}, 0xDEADBEEFu);
    ASSERT_FALSE(is_error(w));
    ASSERT_TRUE(std::get<std::unique_ptr<WalWriter>>(w)->Append(Rec(1)).ok());
  }
  const auto full = Bytes(p);
  for (size_t cut = 1; cut < 32; ++cut) {
    Put(p, std::vector<char>(full.begin(), full.begin() + static_cast<long>(cut)));
    auto r = Open(p);
    ASSERT_FALSE(is_error(r)) << cut;
    EXPECT_EQ(std::get<std::unique_ptr<WalReader>>(r)->state(), TailState::TornTail) << cut;
    EXPECT_EQ(std::get<std::unique_ptr<WalReader>>(r)->valid_bytes(), 0u) << cut;
  }
  for (size_t bit = 0; bit < 32 * 8; ++bit) {
    auto b = full;
    b[bit / 8] = static_cast<char>(b[bit / 8] ^ (1 << (bit % 8)));
    Put(p, b);
    EXPECT_EQ(Code(Open(p)), Status::Code::kCorruption) << bit;
  }
}

// ---- ReplayWal ----

TEST_F(WalReaderTest, ReplayChecksMetricBeforeApplying) {
  Write(1, 5);  // version 1: accepted with any metric
  {
    auto w = WalWriter::Create(env_.get(), dir_ + "/" + wal_segment_name(6), kDim, 6,
                               SyncPolicy::None, uint16_t{0});
    ASSERT_FALSE(is_error(w));
    ASSERT_TRUE(std::get<std::unique_ptr<WalWriter>>(w)->Append(Rec(6)).ok());
  }
  uint64_t last = 0;
  auto apply = [&](const WalRecord& r) {
    last = r.lsn;
    return Status::OK();
  };
  WalReplayResult res;
  EXPECT_EQ(ReplayWal(env_.get(), dir_, kDim, 0, apply, &res, uint16_t{1}).code(),
            Status::Code::kInvalidArgument);
  EXPECT_EQ(last, 5u);  // nothing from the mismatching segment
  EXPECT_TRUE(ReplayWal(env_.get(), dir_, kDim, 0, apply, &res, uint16_t{0}).ok());
  EXPECT_EQ(last, 6u);
}

TEST_F(WalReaderTest, ReplayAcrossSegmentsTruncatesTornTailOfNewest) {
  Write(1, 20);
  const std::string p2 = Write(21, 30);
  auto b = Bytes(p2);
  const auto off = Offsets(b);
  Put(p2, std::vector<char>(b.begin(), b.begin() + static_cast<long>(off[9] + 5)));  // tear rec 30
  std::vector<uint64_t> seen;
  WalReplayResult res;
  Status s = ReplayWal(
      env_.get(), dir_, kDim, 0,
      [&](const WalRecord& r) {
        seen.push_back(r.lsn);
        return Status::OK();
      },
      &res);
  ASSERT_TRUE(s.ok()) << s.ToString();
  ASSERT_EQ(seen.size(), 29u);
  for (size_t i = 0; i < seen.size(); ++i) EXPECT_EQ(seen[i], i + 1);
  EXPECT_EQ(res.last_lsn, 29u);
  EXPECT_EQ(res.newest_tail, TailState::TornTail);
  EXPECT_EQ(res.truncated_bytes, 5u);
  EXPECT_EQ(Bytes(p2).size(), off[9]);  // truncated to valid_bytes
  // Second replay after the truncation is clean, and after_lsn skips what the snapshot has.
  seen.clear();
  s = ReplayWal(
      env_.get(), dir_, kDim, 25,
      [&](const WalRecord& r) {
        seen.push_back(r.lsn);
        return Status::OK();
      },
      &res);
  ASSERT_TRUE(s.ok()) << s.ToString();
  EXPECT_EQ(res.newest_tail, TailState::Clean);
  EXPECT_EQ(seen, (std::vector<uint64_t>{26, 27, 28, 29}));
}

TEST_F(WalReaderTest, ReplayBadEndingInOlderSegmentIsCorruption) {
  const std::string p1 = Write(1, 20);
  Write(21, 30);
  auto b = Bytes(p1);
  Put(p1, std::vector<char>(b.begin(), b.end() - 3));  // torn tail, but not the newest segment
  WalReplayResult res;
  Status s =
      ReplayWal(env_.get(), dir_, kDim, 0, [](const WalRecord&) { return Status::OK(); }, &res);
  EXPECT_EQ(s.code(), Status::Code::kCorruption) << s.ToString();
}

TEST_F(WalReaderTest, ReplayLsnGapIsCorruption) {
  Write(1, 20);
  Write(22, 30);  // lsn 21 missing
  WalReplayResult res;
  auto ok = [](const WalRecord&) { return Status::OK(); };
  EXPECT_EQ(ReplayWal(env_.get(), dir_, kDim, 0, ok, &res).code(), Status::Code::kCorruption);
  // A WAL that starts after the snapshot's last lsn + 1 is a gap too.
  fs::remove(dir_ + "/" + wal_segment_name(1));
  EXPECT_EQ(ReplayWal(env_.get(), dir_, kDim, 0, ok, &res).code(), Status::Code::kCorruption);
  EXPECT_TRUE(ReplayWal(env_.get(), dir_, kDim, 21, ok, &res).ok());
}

TEST_F(WalReaderTest, ReplayDeletesNewestSegmentWithTornHeader) {
  Write(1, 5);
  const std::string p2 = dir_ + "/" + wal_segment_name(6);
  Put(p2, std::vector<char>{'V', 'D', 'B'});  // crash while writing the new segment's header
  WalReplayResult res;
  size_t n = 0;
  Status s = ReplayWal(
      env_.get(), dir_, kDim, 0,
      [&](const WalRecord&) {
        ++n;
        return Status::OK();
      },
      &res);
  ASSERT_TRUE(s.ok()) << s.ToString();
  EXPECT_EQ(n, 5u);
  EXPECT_EQ(res.last_lsn, 5u);
  EXPECT_FALSE(fs::exists(p2));
}

TEST_F(WalReaderTest, ReplayStopsOnApplyError) {
  Write(1, 10);
  WalReplayResult res;
  Status s = ReplayWal(
      env_.get(), dir_, kDim, 0,
      [](const WalRecord& r) {
        return r.lsn == 4 ? Status::IOError("apply failed") : Status::OK();
      },
      &res);
  EXPECT_EQ(s.code(), Status::Code::kIOError);
  EXPECT_EQ(res.applied, 3u);
}
