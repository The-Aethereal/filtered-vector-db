// Robustness of snapshot loading: random corruption, truncation, and sections that are
// well-formed (valid CRC) but semantically wrong. Nothing here may crash or load a changed graph.
// VECDB_FUZZ_ITERS overrides the number of random iterations per fuzz test (default 300).
#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "core/bytes.h"
#include "index/hnsw.h"
#include "meta/metadata_store.h"
#include "storage/posix_env.h"
#include "storage/section_ids.h"
#include "storage/snapshot.h"

namespace vecdb {
namespace {

constexpr int kDefaultIters = 300;

int Iters() {
  const char* e = std::getenv("VECDB_FUZZ_ITERS");
  const int v = e ? std::atoi(e) : 0;
  return v > 0 ? v : kDefaultIters;
}

using Bytes = std::vector<std::byte>;
using Sections = std::map<uint32_t, Bytes>;

const std::vector<uint32_t> kHnswIds = {kSecHnswMeta,         kSecHnswLevels, kSecHnswLevel0,
                                        kSecHnswUpperOffsets, kSecHnswUpper,  kSecHnswVectors};
const std::vector<uint32_t> kMetaIds = {kSecMetaSchema, kSecMetaColumns, kSecMetaInverted};

uint32_t Get32(const Bytes& b, size_t off) {
  uint32_t v;
  std::memcpy(&v, b.data() + off, 4);
  return v;
}
void Put32(Bytes& b, size_t off, uint32_t v) { std::memcpy(b.data() + off, &v, 4); }
uint64_t Get64(const Bytes& b, size_t off) {
  uint64_t v;
  std::memcpy(&v, b.data() + off, 8);
  return v;
}
void Put64(Bytes& b, size_t off, uint64_t v) { std::memcpy(b.data() + off, &v, 8); }

std::string Slurp(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), {});
}
void Spit(const std::string& path, const std::string& s) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  f << s;
}

bool IsRejection(const Status& s) {
  return s.code() == Status::Code::kCorruption || s.code() == Status::Code::kInvalidArgument;
}

// Offsets inside the HNSW meta section.
constexpr size_t kMetaDim = 0, kMetaM = 4, kMetaM0 = 8, kMetaN = 24, kMetaEntry = 32,
                 kMetaMaxLevel = 36;

class SnapshotFuzzTest : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string tmpl = (std::filesystem::temp_directory_path() / "vecdb_fuzz_XXXXXX").string();
    ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
    dir_ = tmpl;
    env_ = NewPosixEnv();
    std::mt19937_64 rng(11);
    std::normal_distribution<float> g;
    HnswParams p;
    p.M = 4;
    p.M0 = 8;
    p.ef_construction = 20;
    HnswIndex idx(kDim, p, l2_sq(detect_simd()), kN);
    std::vector<float> v(kDim);
    for (size_t i = 0; i < kN; ++i) {
      for (auto& x : v) x = g(rng);
      idx.insert(v.data());
    }
    SectionWriter w;
    idx.save(w);
    ASSERT_TRUE(w.commit(env_.get(), dir_, 1).ok());
    hnsw_file_ = Slurp(Path());
    hnsw_secs_ = ReadSections(kHnswIds);
    max_level_ = idx.max_level();

    MetadataStore store(Schema{{"a", "b", "c"}});
    for (uint32_t i = 0; i < 400; ++i) {
      AttrValue av[3] = {{0, i % 50}, {1, i % 7}, {2, static_cast<uint32_t>(rng() % 365)}};
      store.put(i, av);
    }
    SectionWriter mw;
    store.save(mw);
    ASSERT_TRUE(mw.commit(env_.get(), dir_, 1).ok());
    meta_file_ = Slurp(Path());
    meta_secs_ = ReadSections(kMetaIds);
  }
  void TearDown() override {
    std::error_code ec;
    std::filesystem::remove_all(dir_, ec);
  }

  std::string Path() const { return dir_ + "/snap-00000000000000000001.bin"; }

  Sections ReadSections(const std::vector<uint32_t>& ids) {
    auto r = SectionReader::open(env_.get(), Path());
    EXPECT_FALSE(is_error(r));
    auto rd = std::get<SectionReader>(std::move(r));
    Sections out;
    for (uint32_t id : ids) {
      Bytes b(rd.size(id));
      EXPECT_TRUE(rd.read(id, b).ok());
      out[id] = std::move(b);
    }
    return out;
  }
  // Writes the sections with fresh, valid CRCs.
  void WriteSections(const Sections& secs) {
    SectionWriter w;
    for (const auto& [id, b] : secs) w.add(id, b);
    ASSERT_TRUE(w.commit(env_.get(), dir_, 1).ok());
  }

  // open + load of whatever is at Path(). Returns the first error, or ok.
  Status TryHnsw() {
    auto r = SectionReader::open(env_.get(), Path());
    if (is_error(r)) return std::get<Status>(r);
    auto rd = std::get<SectionReader>(std::move(r));
    auto idx = HnswIndex::load(rd);
    if (is_error(idx)) return std::get<Status>(idx);
    // Touch the graph so ASan sees any out-of-range access a bad load let through.
    const auto& h = std::get<std::unique_ptr<HnswIndex>>(idx);
    if (h->size() > 0) {
      std::vector<float> q(h->dim(), 0.5f);
      h->search(q.data(), 5, 20, [](NodeId) { return true; }, FilterMode::Strict);
    }
    return Status::OK();
  }
  Status TryMeta() {
    auto r = SectionReader::open(env_.get(), Path());
    if (is_error(r)) return std::get<Status>(r);
    auto rd = std::get<SectionReader>(std::move(r));
    auto st = MetadataStore::load(rd);
    if (is_error(st)) return std::get<Status>(st);
    const auto& m = std::get<std::unique_ptr<MetadataStore>>(st);
    for (uint32_t i = 0; i < 500; ++i)
      for (AttrId a = 0; a < 3; ++a) (void)m->get(i, a);
    return Status::OK();
  }

  // Every mutation of the raw file must make open or load fail with a rejection code.
  void FuzzFile(const std::string& good, const std::function<Status()>& try_load) {
    std::mt19937_64 rng(123);
    const int iters = Iters();
    for (int it = 0; it < iters; ++it) {
      std::string bad = good;
      const int kind = it % 4;
      std::string what;
      if (kind == 0) {  // flip one bit
        const size_t pos = rng() % bad.size();
        bad[pos] = static_cast<char>(bad[pos] ^ (1 << (rng() % 8)));
        what = "bit flip at " + std::to_string(pos);
      } else if (kind == 1) {  // overwrite 1..8 random bytes (guaranteed to change at least one)
        const size_t cnt = 1 + rng() % 8;
        for (size_t k = 0; k < cnt; ++k) {
          const size_t pos = rng() % bad.size();
          bad[pos] = static_cast<char>(bad[pos] ^ (1 + rng() % 255));
        }
        what = "random byte overwrite";
      } else if (kind == 2) {  // truncate
        bad.resize(rng() % bad.size());
        what = "truncate to " + std::to_string(bad.size());
      } else {  // trailing garbage
        bad.append(1 + rng() % 16, static_cast<char>(rng()));
        what = "append garbage";
      }
      Spit(Path(), bad);
      const Status s = try_load();
      ASSERT_FALSE(s.ok()) << "iteration " << it << ": " << what << " loaded successfully";
      ASSERT_TRUE(IsRejection(s)) << "iteration " << it << ": " << what << ": " << s.ToString();
    }
  }

  // Flip bytes inside a section and re-CRC it: the load may legitimately succeed (a changed
  // vector or a still-valid neighbour), but it must never crash or touch memory out of range.
  void FuzzValidCrc(const Sections& good, const std::function<Status()>& try_load) {
    std::mt19937_64 rng(321);
    const int iters = Iters();
    for (int it = 0; it < iters; ++it) {
      Sections s = good;
      auto sec = s.begin();
      std::advance(sec, rng() % s.size());
      Bytes& b = sec->second;
      if (b.empty()) continue;
      const size_t cnt = 1 + rng() % 4;
      for (size_t k = 0; k < cnt; ++k)
        b[rng() % b.size()] ^= static_cast<std::byte>(1 + rng() % 255);
      WriteSections(s);
      const Status st = try_load();
      if (!st.ok()) {
        ASSERT_TRUE(IsRejection(st)) << "iteration " << it << ": " << st.ToString();
      }
    }
  }

  // Each case mutates a copy of the sections; the re-CRC'd file must be rejected.
  struct Case {
    const char* name;
    std::function<bool(Sections&)> mutate;  // false = not applicable (test bug)
  };
  void ExpectAllRejected(const Sections& good, const std::vector<Case>& cases,
                         const std::function<Status()>& try_load) {
    WriteSections(good);
    ASSERT_TRUE(try_load().ok()) << "unmodified snapshot must load";
    for (const auto& c : cases) {
      Sections s = good;
      ASSERT_TRUE(c.mutate(s)) << c.name << ": mutation not applicable";
      WriteSections(s);
      const Status st = try_load();
      EXPECT_FALSE(st.ok()) << c.name << ": semantically bad snapshot was accepted";
      if (!st.ok()) {
        EXPECT_TRUE(IsRejection(st) || st.code() == Status::Code::kNotFound)
            << c.name << ": " << st.ToString();
      }
    }
  }

  static constexpr uint32_t kDim = 8;
  static constexpr size_t kN = 300;
  std::string dir_;
  std::unique_ptr<Env> env_;
  std::string hnsw_file_, meta_file_;
  Sections hnsw_secs_, meta_secs_;
  int max_level_ = -1;
};

TEST_F(SnapshotFuzzTest, HnswRawCorruptionAndTruncationAreRejected) {
  FuzzFile(hnsw_file_, [&] { return TryHnsw(); });
}

TEST_F(SnapshotFuzzTest, MetadataRawCorruptionAndTruncationAreRejected) {
  FuzzFile(meta_file_, [&] { return TryMeta(); });
}

TEST_F(SnapshotFuzzTest, HnswValidCrcRandomCorruptionNeverCrashes) {
  FuzzValidCrc(hnsw_secs_, [&] { return TryHnsw(); });
}

TEST_F(SnapshotFuzzTest, MetadataValidCrcRandomCorruptionNeverCrashes) {
  FuzzValidCrc(meta_secs_, [&] { return TryMeta(); });
}

TEST_F(SnapshotFuzzTest, HnswSemanticallyBadSectionsAreRejected) {
  const size_t stride = 1 + 8;  // M0 = 8
  const auto first_with_level0_list = [&](const Sections& s) -> long {
    for (size_t i = 0; i < kN; ++i)
      if (Get32(s.at(kSecHnswLevel0), i * stride * 4) > 0) return static_cast<long>(i);
    return -1;
  };
  // A node with level >= 1 and its first upper slot's position (in u32 units).
  const auto first_upper = [&](const Sections& s, size_t& node, size_t& pos) {
    for (size_t i = 0; i < kN; ++i)
      if (std::to_integer<int>(s.at(kSecHnswLevels)[i]) >= 1) {
        node = i;
        pos = Get64(s.at(kSecHnswUpperOffsets), i * 8);
        return true;
      }
    return false;
  };
  const auto meta_set = [](Sections& s, size_t off, uint32_t v) {
    Put32(s[kSecHnswMeta], off, v);
    return true;
  };
  const auto entry = [&](const Sections& s) { return Get32(s.at(kSecHnswMeta), kMetaEntry); };

  std::vector<Case> cases = {
      {"level-0 neighbour id >= n",
       [&](Sections& s) {
         const long i = first_with_level0_list(s);
         if (i < 0) return false;
         Put32(s[kSecHnswLevel0], (static_cast<size_t>(i) * stride + 1) * 4, kN + 5);
         return true;
       }},
      {"level-0 neighbour id = UINT32_MAX",
       [&](Sections& s) {
         const long i = first_with_level0_list(s);
         if (i < 0) return false;
         Put32(s[kSecHnswLevel0], (static_cast<size_t>(i) * stride + 1) * 4, UINT32_MAX);
         return true;
       }},
      {"level-0 count > M0",
       [&](Sections& s) {
         Put32(s[kSecHnswLevel0], 0, 9);
         return true;
       }},
      {"level-0 count = UINT32_MAX",
       [&](Sections& s) {
         Put32(s[kSecHnswLevel0], 0, UINT32_MAX);
         return true;
       }},
      {"node level 17 (> kMaxLevel)",
       [&](Sections& s) {
         s[kSecHnswLevels][5] = static_cast<std::byte>(17);
         return true;
       }},
      {"node level 255",
       [&](Sections& s) {
         s[kSecHnswLevels][5] = static_cast<std::byte>(255);
         return true;
       }},
      {"node level changed without upper lists",
       [&](Sections& s) {
         auto& b = s[kSecHnswLevels][7];
         b = static_cast<std::byte>(std::to_integer<int>(b) + 1);
         return true;
       }},
      {"upper neighbour id >= n",
       [&](Sections& s) {
         size_t node, pos;
         if (!first_upper(s, node, pos)) return false;
         Put32(s[kSecHnswUpper], (pos + 1) * 4, kN + 1);
         return true;
       }},
      {"upper count > M",
       [&](Sections& s) {
         size_t node, pos;
         if (!first_upper(s, node, pos)) return false;
         Put32(s[kSecHnswUpper], pos * 4, 5);
         return true;
       }},
      {"upper neighbour has a lower level than the list's level",
       [&](Sections& s) {
         size_t node, pos;
         if (!first_upper(s, node, pos)) return false;
         // Some node with level 0 as a level-1 neighbour: neighbors() would read out of range.
         for (size_t i = 0; i < kN; ++i)
           if (s[kSecHnswLevels][i] == std::byte{0}) {
             Put32(s[kSecHnswUpper], pos * 4, 1);
             Put32(s[kSecHnswUpper], (pos + 1) * 4, static_cast<uint32_t>(i));
             return true;
           }
         return false;
       }},
      {"upper offsets[0] != 0",
       [&](Sections& s) {
         Put64(s[kSecHnswUpperOffsets], 0, 1);
         return true;
       }},
      {"upper offsets not monotonic",
       [&](Sections& s) {
         Put64(s[kSecHnswUpperOffsets], 10 * 8, Get64(s[kSecHnswUpperOffsets], 11 * 8) + 100);
         return true;
       }},
      {"upper offsets[n] != flat size",
       [&](Sections& s) {
         Put64(s[kSecHnswUpperOffsets], kN * 8, Get64(s[kSecHnswUpperOffsets], kN * 8) + 5);
         return true;
       }},
      {"upper section has a stray u32",
       [&](Sections& s) {
         s[kSecHnswUpper].resize(s[kSecHnswUpper].size() + 4);
         return true;
       }},
      {"upper section size not a multiple of 4",
       [&](Sections& s) {
         s[kSecHnswUpper].push_back(std::byte{0});
         return true;
       }},
      {"meta n = n + 1 (sections too small)",
       [&](Sections& s) {
         Put64(s[kSecHnswMeta], kMetaN, kN + 1);
         return true;
       }},
      {"meta n = n - 1 (vector section too big)",
       [&](Sections& s) {
         Put64(s[kSecHnswMeta], kMetaN, kN - 1);
         return true;
       }},
      {"meta n = 2^40",
       [&](Sections& s) {
         Put64(s[kSecHnswMeta], kMetaN, uint64_t{1} << 40);
         return true;
       }},
      {"meta n = 0 with non-empty sections",
       [&](Sections& s) {
         Put64(s[kSecHnswMeta], kMetaN, 0);
         return true;
       }},
      {"meta dim + 1 (vector section size mismatch)",
       [&](Sections& s) { return meta_set(s, kMetaDim, kDim + 1); }},
      {"meta dim = 0", [&](Sections& s) { return meta_set(s, kMetaDim, 0); }},
      {"meta dim = 2^31", [&](Sections& s) { return meta_set(s, kMetaDim, 1u << 31); }},
      {"meta M = 0", [&](Sections& s) { return meta_set(s, kMetaM, 0); }},
      {"meta M = 1", [&](Sections& s) { return meta_set(s, kMetaM, 1); }},
      {"meta M > M0", [&](Sections& s) { return meta_set(s, kMetaM, 9); }},
      {"meta M0 changed (section sizes mismatch)",
       [&](Sections& s) { return meta_set(s, kMetaM0, 16); }},
      {"meta M0 = UINT32_MAX", [&](Sections& s) { return meta_set(s, kMetaM0, UINT32_MAX); }},
      {"meta entry >= n", [&](Sections& s) { return meta_set(s, kMetaEntry, kN); }},
      {"meta entry = UINT32_MAX", [&](Sections& s) { return meta_set(s, kMetaEntry, UINT32_MAX); }},
      {"meta entry at a node whose level != max_level",
       [&](Sections& s) {
         const uint32_t e = entry(s);
         for (uint32_t i = 0; i < kN; ++i)
           if (i != e && std::to_integer<int>(s[kSecHnswLevels][i]) != max_level_)
             return meta_set(s, kMetaEntry, i);
         return false;
       }},
      {"meta max_level = 17", [&](Sections& s) { return meta_set(s, kMetaMaxLevel, 17); }},
      {"meta max_level = -2",
       [&](Sections& s) { return meta_set(s, kMetaMaxLevel, static_cast<uint32_t>(-2)); }},
      {"meta max_level = -1 with n > 0",
       [&](Sections& s) { return meta_set(s, kMetaMaxLevel, static_cast<uint32_t>(-1)); }},
      {"meta max_level below a node's level (entry moved to a lower node)",
       [&](Sections& s) {
         // Entry and max_level agree with each other but some other node has a higher level.
         for (uint32_t i = 0; i < kN; ++i) {
           const int lv = std::to_integer<int>(s[kSecHnswLevels][i]);
           if (lv < max_level_) {
             meta_set(s, kMetaEntry, i);
             return meta_set(s, kMetaMaxLevel, static_cast<uint32_t>(lv));
           }
         }
         return false;
       }},
      {"meta section has an extra byte",
       [&](Sections& s) {
         s[kSecHnswMeta].push_back(std::byte{0});
         return true;
       }},
      {"meta section too short",
       [&](Sections& s) {
         s[kSecHnswMeta].pop_back();
         return true;
       }},
      {"meta section empty",
       [&](Sections& s) {
         s[kSecHnswMeta].clear();
         return true;
       }},
      {"missing vectors section", [&](Sections& s) { return s.erase(kSecHnswVectors) == 1; }},
      {"missing levels section", [&](Sections& s) { return s.erase(kSecHnswLevels) == 1; }},
  };
  ExpectAllRejected(hnsw_secs_, cases, [&] { return TryHnsw(); });
}

// Metadata section helpers: parse and rebuild the inverted / column sections.
struct MetaParsed {
  std::vector<std::vector<uint32_t>> cols;
  std::vector<std::vector<std::pair<uint32_t, roaring::Roaring>>> inv;
};

MetaParsed ParseMeta(const Sections& s, size_t nattr) {
  MetaParsed p;
  ByteReader cr(s.at(kSecMetaColumns));
  for (size_t a = 0; a < nattr; ++a) {
    const uint64_t len = cr.u64();
    auto raw = cr.bytes(len * 4);
    std::vector<uint32_t> col(len);
    std::memcpy(col.data(), raw.data(), raw.size());
    p.cols.push_back(std::move(col));
  }
  ByteReader ir(s.at(kSecMetaInverted));
  for (size_t a = 0; a < nattr; ++a) {
    p.inv.emplace_back();
    const uint32_t nv = ir.u32();
    for (uint32_t i = 0; i < nv; ++i) {
      const uint32_t value = ir.u32(), nbytes = ir.u32();
      auto raw = ir.bytes(nbytes);
      p.inv.back().emplace_back(
          value, roaring::Roaring::readSafe(reinterpret_cast<const char*>(raw.data()), nbytes));
    }
  }
  return p;
}

void WriteMeta(Sections& s, const MetaParsed& p) {
  ByteWriter cols, inv;
  for (const auto& c : p.cols) {
    cols.u64(c.size());
    cols.bytes(std::as_bytes(std::span<const uint32_t>(c)));
  }
  for (const auto& list : p.inv) {
    inv.u32(static_cast<uint32_t>(list.size()));
    for (const auto& [value, bm] : list) {
      inv.u32(value);
      inv.u32(static_cast<uint32_t>(bm.getSizeInBytes()));
      auto& b = inv.buffer();
      const size_t at = b.size();
      b.resize(at + bm.getSizeInBytes());
      bm.write(reinterpret_cast<char*>(b.data() + at));
    }
  }
  s[kSecMetaColumns].assign(cols.view().begin(), cols.view().end());
  s[kSecMetaInverted].assign(inv.view().begin(), inv.view().end());
}

TEST_F(SnapshotFuzzTest, MetadataSemanticallyBadSectionsAreRejected) {
  ASSERT_EQ(ParseMeta(meta_secs_, 3).cols[0].size(), 400u);
  const auto edit = [&](std::function<bool(MetaParsed&)> f) {
    return [this, f](Sections& s) {
      MetaParsed p = ParseMeta(s, 3);
      if (!f(p)) return false;
      WriteMeta(s, p);
      return true;
    };
  };
  std::vector<Case> cases = {
      {"column value disagrees with its bitmap", edit([](MetaParsed& p) {
         p.cols[1][3] += 1;
         return true;
       })},
      {"column shortened below the bitmap ids", edit([](MetaParsed& p) {
         p.cols[0].resize(100);
         return true;
       })},
      {"column emptied", edit([](MetaParsed& p) {
         p.cols[2].clear();
         return true;
       })},
      {"bitmap with an id beyond the column", edit([](MetaParsed& p) {
         p.inv[1][0].second.add(100000);
         return true;
       })},
      {"bitmap with an id the column maps to another value", edit([](MetaParsed& p) {
         p.inv[1][0].second.add(p.inv[1][1].second.minimum());
         return true;
       })},
      {"empty bitmap", edit([](MetaParsed& p) {
         p.inv[0].emplace_back(9999, roaring::Roaring());
         return true;
       })},
      {"duplicate inverted value", edit([](MetaParsed& p) {
         p.inv[1].push_back(p.inv[1][0]);
         return true;
       })},
      {"schema attr count larger than the sections",
       [](Sections& s) {
         ByteWriter w;
         w.u32(4);
         for (const char* n : {"a", "b", "c", "d"}) w.str(n);
         s[kSecMetaSchema].assign(w.view().begin(), w.view().end());
         return true;
       }},
      {"schema attr count huge",
       [](Sections& s) {
         Put32(s[kSecMetaSchema], 0, UINT32_MAX);
         return true;
       }},
      {"schema name length beyond the section",
       [](Sections& s) {
         Put32(s[kSecMetaSchema], 4, 1000);
         return true;
       }},
      {"column length huge",
       [](Sections& s) {
         Put64(s[kSecMetaColumns], 0, uint64_t{1} << 40);
         return true;
       }},
      {"column length = UINT64_MAX",
       [](Sections& s) {
         Put64(s[kSecMetaColumns], 0, UINT64_MAX);
         return true;
       }},
      {"columns section has trailing bytes",
       [](Sections& s) {
         s[kSecMetaColumns].push_back(std::byte{1});
         return true;
       }},
      {"inverted section has trailing bytes",
       [](Sections& s) {
         s[kSecMetaInverted].push_back(std::byte{1});
         return true;
       }},
      {"inverted value count huge",
       [](Sections& s) {
         Put32(s[kSecMetaInverted], 0, UINT32_MAX);
         return true;
       }},
      {"bitmap byte length beyond the section",
       [](Sections& s) {
         Put32(s[kSecMetaInverted], 8, UINT32_MAX);
         return true;
       }},
      {"bitmap byte length 1 short",
       [](Sections& s) {
         Put32(s[kSecMetaInverted], 8, Get32(s[kSecMetaInverted], 8) - 1);
         return true;
       }},
      {"bitmap bytes are garbage",
       [](Sections& s) {
         const uint32_t nbytes = Get32(s[kSecMetaInverted], 8);
         for (uint32_t i = 0; i < nbytes; ++i) s[kSecMetaInverted][12 + i] = std::byte{0xAB};
         return true;
       }},
      {"missing columns section", [](Sections& s) { return s.erase(kSecMetaColumns) == 1; }},
  };
  ExpectAllRejected(meta_secs_, cases, [&] { return TryMeta(); });
}

}  // namespace
}  // namespace vecdb
