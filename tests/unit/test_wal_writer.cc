#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "storage/crc32c.h"
#include "storage/posix_env.h"
#include "storage/recording_env.h"
#include "storage/wal.h"

namespace vecdb {
namespace {

std::span<const std::byte> Bytes(const std::string& s) {
  return {reinterpret_cast<const std::byte*>(s.data()), s.size()};
}

std::vector<uint8_t> ReadFileBytes(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

WalRecord Del(uint64_t lsn, VecId id) { return WalRecord{RecType::Delete, lsn, id, {}, {}}; }

// Env wrapper that can fail the Nth Sync / Nth Append on files it creates, and counts calls that
// reach it.
struct Faults {
  int syncs = 0;
  int appends = 0;
  int fail_sync_at = -1;    // 1-based index of the Sync call that fails
  int fail_append_at = -1;  // 1-based index of the Append call that fails
};

class FaultFile final : public WritableFile {
 public:
  FaultFile(Faults* f, std::unique_ptr<WritableFile> base) : f_(f), base_(std::move(base)) {}
  Status Append(std::span<const std::byte> d) override {
    if (++f_->appends == f_->fail_append_at) return Status::IOError("injected append failure");
    return base_->Append(d);
  }
  Status Sync() override {
    if (++f_->syncs == f_->fail_sync_at) return Status::IOError("injected sync failure");
    return base_->Sync();
  }
  Status Close() override { return base_->Close(); }

 private:
  Faults* f_;
  std::unique_ptr<WritableFile> base_;
};

class FaultEnv final : public Env {
 public:
  FaultEnv(Env* base, Faults* f) : base_(base), f_(f) {}
  Status NewWritableFile(const std::string& p, std::unique_ptr<WritableFile>* out) override {
    std::unique_ptr<WritableFile> w;
    Status s = base_->NewWritableFile(p, &w);
    if (s.ok()) *out = std::make_unique<FaultFile>(f_, std::move(w));
    return s;
  }
  Status NewAppendableFile(const std::string& p, std::unique_ptr<WritableFile>* out) override {
    return base_->NewAppendableFile(p, out);
  }
  Status NewSequentialFile(const std::string& p, std::unique_ptr<SequentialFile>* out) override {
    return base_->NewSequentialFile(p, out);
  }
  uint64_t FileSize(const std::string& p) override { return base_->FileSize(p); }
  Status Rename(const std::string& a, const std::string& b) override { return base_->Rename(a, b); }
  Status SyncDir(const std::string& d) override { return base_->SyncDir(d); }
  Status Truncate(const std::string& p, uint64_t n) override { return base_->Truncate(p, n); }
  Status List(const std::string& d, std::vector<std::string>* o) override {
    return base_->List(d, o);
  }
  Status Remove(const std::string& p) override { return base_->Remove(p); }

 private:
  Env* base_;
  Faults* f_;
};

class WalWriterTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (std::filesystem::temp_directory_path() / "vecdb_wal_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    dir_ = tmpl;
    env_ = NewPosixEnv();
  }
  void TearDown() override {
    std::error_code ec;
    std::filesystem::remove_all(dir_, ec);
  }
  std::string P(const std::string& name) const { return dir_ + "/" + name; }

  std::unique_ptr<WalWriter> MakeWriter(Env* env, const std::string& path, uint32_t dim,
                                        uint64_t first_lsn, SyncPolicy policy) {
    auto r = WalWriter::Create(env, path, dim, first_lsn, policy);
    EXPECT_FALSE(is_error(r)) << (is_error(r) ? std::get<Status>(r).ToString() : "");
    if (is_error(r)) return nullptr;
    return std::get<std::unique_ptr<WalWriter>>(std::move(r));
  }

  std::string dir_;
  std::unique_ptr<Env> env_;
};

TEST(Crc32c, CheckValueAndExtend) {
  const std::string s = "123456789";
  EXPECT_EQ(crc32c(Bytes(s)), 0xE3069283u);
  EXPECT_EQ(crc32c({}), 0u);
  for (size_t cut = 0; cut <= s.size(); ++cut) {
    uint32_t c = crc32c(Bytes(s.substr(0, cut)));
    c = crc32c_extend(c, Bytes(s.substr(cut)));
    EXPECT_EQ(c, 0xE3069283u) << "cut=" << cut;
  }
}

TEST_F(WalWriterTest, WorkedExampleFromSpec) {
  {
    auto w = MakeWriter(env_.get(), P("a.log"), 128, 1, SyncPolicy::EveryRecord);
    ASSERT_TRUE(w);
  }
  const std::vector<uint8_t> want_header = {
      0x56, 0x44, 0x42, 0x57, 0x41, 0x4c, 0x30, 0x31,  // magic "VDBWAL01"
      0x01, 0x00, 0x00, 0x00,                          // version 1
      0x80, 0x00, 0x00, 0x00,                          // dim 128
      0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // first_lsn 1
      0x43, 0x1f, 0x40, 0x23,                          // header_crc 0x23401F43
  };
  EXPECT_EQ(ReadFileBytes(P("a.log")), want_header);

  {
    auto w = MakeWriter(env_.get(), P("b.log"), 128, 7, SyncPolicy::EveryRecord);
    ASSERT_TRUE(w);
    ASSERT_TRUE(w->Append(Del(7, 42)).ok());
  }
  const std::vector<uint8_t> want_record = {
      0x10, 0x00, 0x00, 0x00,                          // payload_len 16
      0xea, 0x51, 0x8b, 0xa9,                          // crc 0xA98B51EA
      0x02,                                            // type Delete
      0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // lsn 7
      0x2a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // id 42
  };
  std::vector<uint8_t> got = ReadFileBytes(P("b.log"));
  ASSERT_EQ(got.size(), 28u + 25u);
  EXPECT_EQ(std::vector<uint8_t>(got.begin() + 28, got.end()), want_record);
}

TEST_F(WalWriterTest, Version2HeaderRecordsMetric) {
  auto r = WalWriter::Create(env_.get(), P("v2.log"), 128, 1, SyncPolicy::EveryRecord, uint16_t{2});
  ASSERT_FALSE(is_error(r));
  const std::vector<uint8_t> got = ReadFileBytes(P("v2.log"));
  ASSERT_EQ(got.size(), 28u);  // same size as version 1
  EXPECT_EQ(std::vector<uint8_t>(got.begin() + 8, got.begin() + 12),
            (std::vector<uint8_t>{0x02, 0x00, 0x02, 0x00}));  // version 2, metric 2 (cosine)
  auto rd = WalReader::Open(env_.get(), P("v2.log"), 128);
  ASSERT_FALSE(is_error(rd));
  EXPECT_EQ(std::get<std::unique_ptr<WalReader>>(rd)->metric(), std::optional<uint16_t>(2));
}

TEST_F(WalWriterTest, Version3HeaderRecordsSchemaCrc) {
  const uint32_t crc = schema_crc(Schema{{"category", "year"}});
  EXPECT_NE(crc, schema_crc(Schema{{"year", "category"}}));
  EXPECT_NE(schema_crc(Schema{{"ab", "c"}}), schema_crc(Schema{{"a", "bc"}}));
  {
    auto r = WalWriter::Create(env_.get(), P("v3.log"), 128, 7, SyncPolicy::EveryRecord,
                               uint16_t{1}, crc);
    ASSERT_FALSE(is_error(r));
    ASSERT_TRUE(std::get<std::unique_ptr<WalWriter>>(r)->Append(Del(7, 42)).ok());
  }
  const std::vector<uint8_t> got = ReadFileBytes(P("v3.log"));
  ASSERT_EQ(got.size(), 32u + 25u);
  EXPECT_EQ(std::vector<uint8_t>(got.begin() + 8, got.begin() + 12),
            (std::vector<uint8_t>{0x03, 0x00, 0x01, 0x00}));  // version 3, metric 1 (ip)
  auto rd = WalReader::Open(env_.get(), P("v3.log"), 128);
  ASSERT_FALSE(is_error(rd));
  WalReader& r = *std::get<std::unique_ptr<WalReader>>(rd);
  EXPECT_EQ(r.metric(), std::optional<uint16_t>(1));
  EXPECT_EQ(r.schema_crc(), std::optional<uint32_t>(crc));
  EXPECT_EQ(r.first_lsn(), 7u);
  auto rec = r.Next();
  ASSERT_TRUE(rec.has_value());
  EXPECT_EQ(rec->id, 42u);
  EXPECT_FALSE(r.Next().has_value());
  EXPECT_TRUE(is_error(WalWriter::Create(env_.get(), P("x.log"), 128, 1, SyncPolicy::EveryRecord,
                                         std::nullopt, crc)));
}

TEST_F(WalWriterTest, HandAnnotatedHexdump) {
  {
    auto w = MakeWriter(env_.get(), P("c.log"), 2, 1, SyncPolicy::EveryRecord);
    ASSERT_TRUE(w);
    WalRecord ins{RecType::Insert, 1, 5, {1.0f, -2.0f}, {{0, 7}, {3, 9}}};
    ASSERT_TRUE(w->Append(ins).ok());
    ASSERT_TRUE(w->Append(Del(2, 5)).ok());
    EXPECT_EQ(w->last_lsn(), 2u);
  }
  // CRCs below were computed independently with a Python CRC32C implementation.
  const std::vector<uint8_t> want = {
      // ---- file header (28 bytes) ----
      0x56, 0x44, 0x42, 0x57, 0x41, 0x4c, 0x30, 0x31,  // magic "VDBWAL01"
      0x01, 0x00, 0x00, 0x00,                          // version = 1
      0x02, 0x00, 0x00, 0x00,                          // dim = 2
      0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // first_lsn = 1
      0xbb, 0x77, 0xed, 0x88,                          // header_crc = 0x88ED77BB
      // ---- record 1: Insert (9-byte header + 38-byte payload) ----
      0x26, 0x00, 0x00, 0x00,                          // payload_len = 38 (18 + 4*2 + 6*2)
      0xf9, 0x88, 0xa3, 0x4b,                          // crc = 0x4BA388F9
      0x01,                                            // type = Insert
      0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // lsn = 1
      0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // id = 5
      0x00, 0x00, 0x80, 0x3f,                          // vec[0] = 1.0f (0x3F800000)
      0x00, 0x00, 0x00, 0xc0,                          // vec[1] = -2.0f (0xC0000000)
      0x02, 0x00,                                      // n_attrs = 2
      0x00, 0x00,                                      // attr[0].attr_id = 0
      0x07, 0x00, 0x00, 0x00,                          // attr[0].value = 7
      0x03, 0x00,                                      // attr[1].attr_id = 3
      0x09, 0x00, 0x00, 0x00,                          // attr[1].value = 9
      // ---- record 2: Delete (9-byte header + 16-byte payload) ----
      0x10, 0x00, 0x00, 0x00,                          // payload_len = 16
      0xb8, 0x94, 0xe1, 0x28,                          // crc = 0x28E194B8
      0x02,                                            // type = Delete
      0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // lsn = 2
      0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // id = 5
  };
  EXPECT_EQ(ReadFileBytes(P("c.log")), want);
}

// ---- test-local spec parser for the round trip ----
uint64_t GetLE(const std::vector<uint8_t>& b, size_t off, int n) {
  uint64_t v = 0;
  for (int i = 0; i < n; ++i)
    v |= static_cast<uint64_t>(b[off + static_cast<size_t>(i)]) << (8 * i);
  return v;
}
uint32_t CrcOf(const std::vector<uint8_t>& b, size_t off, size_t len) {
  return crc32c({reinterpret_cast<const std::byte*>(b.data() + off), len});
}

TEST_F(WalWriterTest, RoundTrip10kRecords) {
  constexpr uint32_t kDim = 8;
  std::mt19937_64 rng(12345);
  std::vector<WalRecord> written;
  {
    auto w = MakeWriter(env_.get(), P("rt.log"), kDim, 1, SyncPolicy::EveryRecord);
    ASSERT_TRUE(w);
    for (uint64_t lsn = 1; lsn <= 10000; ++lsn) {
      WalRecord r;
      r.lsn = lsn;
      r.id = rng() % 5000;
      if (rng() % 3 == 0) {
        r.type = RecType::Delete;
      } else {
        r.type = RecType::Insert;
        for (uint32_t i = 0; i < kDim; ++i) {
          r.vec.push_back(static_cast<float>(static_cast<int64_t>(rng() % 2001) - 1000) / 7.0f);
        }
        uint32_t n = static_cast<uint32_t>(rng() % (kMaxAttrs + 1));
        AttrId a = 0;
        for (uint32_t i = 0; i < n; ++i) {
          a = static_cast<AttrId>(a + 1 + rng() % 3);
          r.attrs.push_back({a, static_cast<uint32_t>(rng())});
        }
      }
      ASSERT_TRUE(w->Append(r).ok()) << lsn;
      written.push_back(std::move(r));
    }
    EXPECT_EQ(w->last_lsn(), 10000u);
  }

  std::vector<uint8_t> f = ReadFileBytes(P("rt.log"));
  ASSERT_GE(f.size(), 28u);
  EXPECT_EQ(std::string(f.begin(), f.begin() + 8), "VDBWAL01");
  EXPECT_EQ(GetLE(f, 8, 4), 1u);
  EXPECT_EQ(GetLE(f, 12, 4), kDim);
  EXPECT_EQ(GetLE(f, 16, 8), 1u);
  EXPECT_EQ(GetLE(f, 24, 4), CrcOf(f, 0, 24));

  size_t off = 28;
  for (const WalRecord& want : written) {
    ASSERT_LE(off + 9, f.size());
    uint32_t len = static_cast<uint32_t>(GetLE(f, off, 4));
    uint32_t crc = static_cast<uint32_t>(GetLE(f, off + 4, 4));
    uint8_t type = f[off + 8];
    ASSERT_LE(off + 9 + len, f.size());
    // crc covers payload_len ‖ type ‖ payload
    std::vector<uint8_t> covered(f.begin() + static_cast<long>(off),
                                 f.begin() + static_cast<long>(off + 4));
    covered.push_back(type);
    covered.insert(covered.end(), f.begin() + static_cast<long>(off + 9),
                   f.begin() + static_cast<long>(off + 9 + len));
    ASSERT_EQ(crc, CrcOf(covered, 0, covered.size())) << "lsn " << want.lsn;

    size_t p = off + 9;
    ASSERT_EQ(GetLE(f, p, 8), want.lsn);
    ASSERT_EQ(GetLE(f, p + 8, 8), want.id);
    p += 16;
    if (want.type == RecType::Delete) {
      ASSERT_EQ(type, 2);
      ASSERT_EQ(len, 16u);
    } else {
      ASSERT_EQ(type, 1);
      for (uint32_t i = 0; i < kDim; ++i, p += 4) {
        uint32_t bits = static_cast<uint32_t>(GetLE(f, p, 4));
        float v;
        std::memcpy(&v, &bits, sizeof v);
        ASSERT_EQ(v, want.vec[i]);
      }
      size_t n = GetLE(f, p, 2);
      p += 2;
      ASSERT_EQ(n, want.attrs.size());
      ASSERT_EQ(len, 18 + 4 * kDim + 6 * n);
      for (size_t i = 0; i < n; ++i, p += 6) {
        ASSERT_EQ(GetLE(f, p, 2), want.attrs[i].attr);
        ASSERT_EQ(GetLE(f, p + 2, 4), want.attrs[i].value);
      }
    }
    ASSERT_EQ(p, off + 9 + len);
    off = p;
  }
  EXPECT_EQ(off, f.size());
}

TEST_F(WalWriterTest, CallOrderEveryRecord) {
  RecordingEnv rec(env_.get());
  const std::string p = P("o.log");
  auto w = MakeWriter(&rec, p, 4, 1, SyncPolicy::EveryRecord);
  ASSERT_TRUE(w);
  WalRecord ins{RecType::Insert, 1, 1, {1, 2, 3, 4}, {{1, 1}}};
  ASSERT_TRUE(w->Append(ins).ok());
  ASSERT_TRUE(w->Append(Del(2, 1)).ok());
  ASSERT_TRUE(w->Append(Del(3, 2)).ok());
  const std::vector<std::string> want = {
      "NewWritableFile " + p,
      "Append " + p + " 28",
      "Sync " + p,
      "SyncDir " + dir_,
      "Append " + p + " " + std::to_string(9 + 18 + 16 + 6),
      "Sync " + p,
      "Append " + p + " 25",
      "Sync " + p,
      "Append " + p + " 25",
      "Sync " + p,
  };
  EXPECT_EQ(rec.calls(), want);
}

TEST_F(WalWriterTest, EveryNSyncsInBatches) {
  RecordingEnv rec(env_.get());
  const std::string p = P("n.log");
  auto w = MakeWriter(&rec, p, 4, 1, SyncPolicy::EveryN);
  ASSERT_TRUE(w);
  auto count = [&](const std::string& prefix) {
    int n = 0;
    for (const std::string& c : rec.calls()) n += c.rfind(prefix, 0) == 0;
    return n;
  };
  EXPECT_EQ(count("Sync " + p), 1);  // header
  for (uint32_t i = 1; i < kWalSyncEveryN; ++i) ASSERT_TRUE(w->Append(Del(i, i)).ok());
  EXPECT_EQ(count("Sync " + p), 1);  // N-1 records: still unsynced
  for (uint32_t i = kWalSyncEveryN; i <= 2 * kWalSyncEveryN; ++i) {
    ASSERT_TRUE(w->Append(Del(i, i)).ok());
  }
  EXPECT_EQ(count("Sync " + p), 3);  // header + 2 batches
  size_t before = rec.calls().size();
  ASSERT_TRUE(w->Sync().ok());  // nothing pending
  EXPECT_EQ(rec.calls().size(), before);
  EXPECT_EQ(count("Sync " + p), 3);
  ASSERT_TRUE(w->Append(Del(2 * kWalSyncEveryN + 1, 1)).ok());
  ASSERT_TRUE(w->Sync().ok());  // one pending -> real sync
  EXPECT_EQ(count("Sync " + p), 4);
}

TEST_F(WalWriterTest, NonePolicyNeverSyncsImplicitly) {
  RecordingEnv rec(env_.get());
  const std::string p = P("none.log");
  auto w = MakeWriter(&rec, p, 4, 1, SyncPolicy::None);
  ASSERT_TRUE(w);
  for (uint32_t i = 1; i <= 3 * kWalSyncEveryN; ++i) ASSERT_TRUE(w->Append(Del(i, i)).ok());
  int syncs = 0;
  for (const std::string& c : rec.calls()) syncs += c.rfind("Sync " + p, 0) == 0;
  EXPECT_EQ(syncs, 1);
}

TEST_F(WalWriterTest, SyncFailurePoisons) {
  Faults faults;
  faults.fail_sync_at = 3;  // 1 = header, 2 = first record, 3 = second record
  FaultEnv env(env_.get(), &faults);
  auto w = MakeWriter(&env, P("f.log"), 4, 1, SyncPolicy::EveryRecord);
  ASSERT_TRUE(w);
  ASSERT_TRUE(w->Append(Del(1, 1)).ok());
  EXPECT_FALSE(w->poisoned());
  EXPECT_FALSE(w->Append(Del(2, 2)).ok());
  EXPECT_TRUE(w->poisoned());

  const int appends = faults.appends;
  const int syncs = faults.syncs;
  for (int i = 0; i < 3; ++i) {
    Status a = w->Append(Del(3, 3));
    EXPECT_FALSE(a.ok());
    EXPECT_NE(a.message().find("poisoned"), std::string::npos);
    EXPECT_FALSE(w->Sync().ok());
  }
  EXPECT_EQ(faults.appends, appends);  // nothing further reached the env
  EXPECT_EQ(faults.syncs, syncs);      // and the failed fsync was never retried
}

TEST_F(WalWriterTest, ExplicitSyncFailurePoisons) {
  Faults faults;
  faults.fail_sync_at = 2;
  FaultEnv env(env_.get(), &faults);
  auto w = MakeWriter(&env, P("g.log"), 4, 1, SyncPolicy::None);
  ASSERT_TRUE(w);
  ASSERT_TRUE(w->Append(Del(1, 1)).ok());
  EXPECT_FALSE(w->Sync().ok());
  EXPECT_FALSE(w->Sync().ok());
  EXPECT_FALSE(w->Append(Del(2, 1)).ok());
  EXPECT_EQ(faults.syncs, 2);
  EXPECT_EQ(faults.appends, 2);  // header + first record only
}

TEST_F(WalWriterTest, AppendFailurePoisons) {
  Faults faults;
  faults.fail_append_at = 3;  // 1 = header, 2 = first record, 3 = second record
  FaultEnv env(env_.get(), &faults);
  auto w = MakeWriter(&env, P("h.log"), 4, 1, SyncPolicy::EveryRecord);
  ASSERT_TRUE(w);
  ASSERT_TRUE(w->Append(Del(1, 1)).ok());
  EXPECT_FALSE(w->Append(Del(2, 2)).ok());
  EXPECT_TRUE(w->poisoned());
  const int appends = faults.appends;
  const int syncs = faults.syncs;
  EXPECT_FALSE(w->Append(Del(2, 2)).ok());
  EXPECT_FALSE(w->Sync().ok());
  EXPECT_EQ(faults.appends, appends);
  EXPECT_EQ(faults.syncs, syncs);
  EXPECT_EQ(w->last_lsn(), 1u);
}

TEST_F(WalWriterTest, InvalidArgumentsDoNotPoison) {
  auto w = MakeWriter(env_.get(), P("v.log"), 2, 5, SyncPolicy::EveryRecord);
  ASSERT_TRUE(w);
  EXPECT_EQ(w->last_lsn(), 4u);

  EXPECT_EQ(w->Append(Del(6, 1)).code(), Status::Code::kInvalidArgument);  // lsn gap
  EXPECT_EQ(w->Append(Del(4, 1)).code(), Status::Code::kInvalidArgument);  // lsn repeat
  WalRecord bad_dim{RecType::Insert, 5, 1, {1.0f}, {}};
  EXPECT_EQ(w->Append(bad_dim).code(), Status::Code::kInvalidArgument);
  WalRecord unsorted{RecType::Insert, 5, 1, {1.0f, 2.0f}, {{2, 1}, {1, 1}}};
  EXPECT_EQ(w->Append(unsorted).code(), Status::Code::kInvalidArgument);
  WalRecord dup{RecType::Insert, 5, 1, {1.0f, 2.0f}, {{1, 1}, {1, 2}}};
  EXPECT_EQ(w->Append(dup).code(), Status::Code::kInvalidArgument);
  WalRecord many{RecType::Insert, 5, 1, {1.0f, 2.0f}, {}};
  for (uint32_t i = 0; i <= kMaxAttrs; ++i) many.attrs.push_back({static_cast<AttrId>(i), 0});
  EXPECT_EQ(w->Append(many).code(), Status::Code::kInvalidArgument);
  WalRecord del_vec{RecType::Delete, 5, 1, {1.0f}, {}};
  EXPECT_EQ(w->Append(del_vec).code(), Status::Code::kInvalidArgument);
  WalRecord del_attr{RecType::Delete, 5, 1, {}, {{0, 1}}};
  EXPECT_EQ(w->Append(del_attr).code(), Status::Code::kInvalidArgument);

  EXPECT_FALSE(w->poisoned());
  EXPECT_EQ(w->last_lsn(), 4u);
  ASSERT_TRUE(w->Append(Del(5, 1)).ok());
  many.attrs.pop_back();  // exactly kMaxAttrs is fine
  many.lsn = 6;
  ASSERT_TRUE(w->Append(many).ok());
  EXPECT_EQ(w->last_lsn(), 6u);
}

TEST_F(WalWriterTest, CreateRejectsBadArgsAndMissingDir) {
  auto r0 = WalWriter::Create(env_.get(), P("z.log"), 2, 0, SyncPolicy::EveryRecord);
  ASSERT_TRUE(is_error(r0));
  EXPECT_EQ(std::get<Status>(r0).code(), Status::Code::kInvalidArgument);
  auto r1 = WalWriter::Create(env_.get(), P("no_such_dir/z.log"), 2, 1, SyncPolicy::EveryRecord);
  EXPECT_TRUE(is_error(r1));
}

}  // namespace
}  // namespace vecdb
