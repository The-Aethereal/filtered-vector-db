// vecdb: command line over VecDB.
//
//   vecdb create --dir D --dim N --attrs a,b,c [--metric l2|ip|cosine] [--M 16] [--efc 200]
//   vecdb insert --dir D --id ID --vec "x,y,..." [--attr a=1 ...]
//   vecdb load-fvecs|build --dir D --file F.fvecs [--attrs F.ivecs] [--attr-names a,b,c]
//                    [--metric ..] [--M ..] [--efc ..] [--first-id 0] [--limit N]
//   vecdb search --dir D (--vec "x,y,..." | --query-file Q.fvecs [--row I]) [--k 10]
//                [--filter "category = 3 AND day IN [1,2]"] [--strategy
//                auto|pre|post|strict|permissive]
//   vecdb delete --dir D --id ID
//   vecdb checkpoint --dir D        vecdb compact --dir D        vecdb stats --dir D
//
// Settings (dim, metric, schema, HNSW params) live in D/vecdb.meta (little-endian, field by field).
// Bulk load opens with SyncPolicy::None and checkpoints once at the end: until then it is not
// durable. Cosine is done by normalising vectors here and using the inner-product metric.
// Exit code: 0 ok, 1 operation failed, 2 usage error.
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <span>
#include <sstream>
#include <string>
#include <vector>

#include "core/bytes.h"
#include "io/vecs.h"
#include "meta/filter_parse.h"
#include "vecdb/db.h"

using namespace vecdb;
namespace fs = std::filesystem;

namespace {

constexpr char kMetaName[] = "vecdb.meta";
constexpr uint32_t kMetaMagic = 0x4D434456;  // "VDCM"
constexpr uint32_t kMetaVersion = 1;

[[noreturn]] void Usage(const std::string& m) {
  std::fprintf(stderr, "vecdb: %s\n(see the header comment of tools/vecdb_cli.cc for usage)\n",
               m.c_str());
  std::exit(2);
}
[[noreturn]] void Fail(const std::string& m) {
  std::fprintf(stderr, "vecdb: %s\n", m.c_str());
  std::exit(1);
}
void Check(const Status& s, const char* what) {
  if (!s.ok()) Fail(std::string(what) + ": " + s.ToString());
}

struct Args {
  std::map<std::string, std::vector<std::string>> kv;
  bool has(const std::string& k) const { return kv.count(k) != 0; }
  std::string get(const std::string& k, const std::string& def = "") const {
    auto it = kv.find(k);
    return it == kv.end() ? def : it->second.back();
  }
  std::string need(const std::string& k) const {
    if (!has(k)) Usage("missing --" + k);
    return get(k);
  }
};

Args ParseArgs(int argc, char** argv, int from) {
  Args a;
  for (int i = from; i < argc; ++i) {
    std::string k = argv[i];
    if (k.rfind("--", 0) != 0) Usage("unexpected argument '" + k + "'");
    k = k.substr(2);
    if (i + 1 >= argc) Usage("--" + k + " needs a value");
    a.kv[k].push_back(argv[++i]);
  }
  return a;
}

uint64_t ParseU64(const std::string& s, const char* what) {
  char* end = nullptr;
  errno = 0;
  const unsigned long long v = std::strtoull(s.c_str(), &end, 10);
  if (s.empty() || *end != '\0' || errno != 0 || s[0] == '-')
    Usage(std::string("bad number for ") + what + ": '" + s + "'");
  return v;
}

std::vector<std::string> Split(const std::string& s, char sep) {
  std::vector<std::string> out;
  std::string cur;
  for (char c : s) {
    if (c == sep) {
      out.push_back(cur);
      cur.clear();
    } else {
      cur += c;
    }
  }
  out.push_back(cur);
  return out;
}

std::vector<float> ParseVec(const std::string& s) {
  std::string t = s;
  std::replace(t.begin(), t.end(), ',', ' ');
  std::istringstream is(t);
  std::vector<float> v;
  std::string tok;
  while (is >> tok) {
    char* end = nullptr;
    const float f = std::strtof(tok.c_str(), &end);
    if (*end != '\0') Usage("bad vector component '" + tok + "'");
    v.push_back(f);
  }
  return v;
}

// ---- meta file ----
struct CliMeta {
  uint32_t dim = 0;
  uint32_t metric = 0;  // 0 l2, 1 ip, 2 cosine
  uint32_t M = 16, M0 = 32, efc = 200;
  uint64_t seed = 42;
  std::vector<std::string> attrs;
};

uint32_t ParseMetric(const std::string& s) {
  if (s == "l2") return 0;
  if (s == "ip") return 1;
  if (s == "cosine") return 2;
  Usage("--metric must be l2, ip or cosine");
}

Status WriteMeta(const std::string& dir, const CliMeta& m) {
  ByteWriter w;
  w.u32(kMetaMagic);
  w.u32(kMetaVersion);
  w.u32(m.dim);
  w.u32(m.metric);
  w.u32(m.M);
  w.u32(m.M0);
  w.u32(m.efc);
  w.u64(m.seed);
  w.u32(static_cast<uint32_t>(m.attrs.size()));
  for (const auto& a : m.attrs) w.str(a);
  const std::string path = dir + "/" + kMetaName;
  const std::string tmp = path + ".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) return Status::IOError("cannot write " + tmp);
    f.write(reinterpret_cast<const char*>(w.view().data()),
            static_cast<std::streamsize>(w.view().size()));
    f.flush();
    if (!f) return Status::IOError("write failed: " + tmp);
  }
  std::error_code ec;
  fs::rename(tmp, path, ec);
  if (ec) return Status::IOError("rename " + tmp + ": " + ec.message());
  return Status::OK();
}

bool MetaExists(const std::string& dir) { return fs::exists(dir + "/" + kMetaName); }

Result<CliMeta> ReadMeta(const std::string& dir) {
  const std::string path = dir + "/" + kMetaName;
  std::ifstream f(path, std::ios::binary);
  if (!f) return Status::NotFound(path + " not found (run 'vecdb create' first)");
  std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  ByteReader r(
      std::span<const std::byte>(reinterpret_cast<const std::byte*>(raw.data()), raw.size()));
  CliMeta m;
  if (r.u32() != kMetaMagic) return Status::Corruption(path + ": bad magic");
  if (r.u32() != kMetaVersion) return Status::Corruption(path + ": unsupported version");
  m.dim = r.u32();
  m.metric = r.u32();
  m.M = r.u32();
  m.M0 = r.u32();
  m.efc = r.u32();
  m.seed = r.u64();
  const uint32_t n = r.u32();
  if (n > 1024) return Status::Corruption(path + ": too many attributes");
  for (uint32_t i = 0; i < n && r.ok(); ++i) m.attrs.push_back(r.str());
  if (!r.done() || m.dim == 0 || m.metric > 2) return Status::Corruption(path + ": malformed");
  return m;
}

CliMeta LoadMeta(const std::string& dir) {
  auto r = ReadMeta(dir);
  if (is_error(r)) Fail(std::get<Status>(r).ToString());
  return std::get<CliMeta>(std::move(r));
}

Options MakeOptions(const std::string& dir, const CliMeta& m, SyncPolicy sync) {
  Options o;
  o.dir = dir;
  o.dim = m.dim;
  o.schema.attrs = m.attrs;
  o.hnsw.M = m.M;
  o.hnsw.M0 = m.M0;
  o.hnsw.ef_construction = m.efc;
  o.hnsw.seed = m.seed;
  o.metric = m.metric == 0 ? Metric::L2 : Metric::InnerProduct;  // cosine = normalised ip
  o.sync = sync;
  return o;
}

std::unique_ptr<VecDB> OpenDb(const std::string& dir, const CliMeta& m, SyncPolicy sync) {
  auto r = VecDB::Open(MakeOptions(dir, m, sync));
  if (is_error(r)) Fail("open: " + std::get<Status>(r).ToString());
  return std::get<std::unique_ptr<VecDB>>(std::move(r));
}

void Normalize(const CliMeta& m, float* v) {
  if (m.metric != 2) return;
  double n = 0;
  for (uint32_t i = 0; i < m.dim; ++i) n += double{v[i]} * v[i];
  if (n <= 0) return;
  const auto inv = static_cast<float>(1.0 / std::sqrt(n));
  for (uint32_t i = 0; i < m.dim; ++i) v[i] *= inv;
}

void ApplyHnswFlags(const Args& a, CliMeta* m) {
  if (a.has("metric")) m->metric = ParseMetric(a.get("metric"));
  if (a.has("M")) {
    m->M = static_cast<uint32_t>(ParseU64(a.get("M"), "--M"));
    m->M0 = 2 * m->M;
  }
  if (a.has("efc")) m->efc = static_cast<uint32_t>(ParseU64(a.get("efc"), "--efc"));
  if (m->M < 2 || m->M > 1024) Usage("--M must be in 2..1024");
  if (m->efc < 1) Usage("--efc must be >= 1");
}

CliMeta CreateMeta(const Args& a, uint32_t dim, const std::vector<std::string>& attrs) {
  CliMeta m;
  m.dim = dim;
  m.attrs = attrs;
  ApplyHnswFlags(a, &m);
  return m;
}

std::vector<std::string> NamesFromFlag(const std::string& s) {
  std::vector<std::string> names;
  if (s.empty()) return names;
  for (auto& n : Split(s, ',')) {
    if (n.empty()) Usage("empty attribute name in --attrs");
    names.push_back(n);
  }
  return names;
}

// ---- commands ----
int CmdCreate(const Args& a) {
  const std::string dir = a.need("dir");
  if (MetaExists(dir)) Fail(dir + " already holds a vecdb (" + kMetaName + " exists)");
  const auto dim = static_cast<uint32_t>(ParseU64(a.need("dim"), "--dim"));
  if (dim == 0) Usage("--dim must be > 0");
  CliMeta m = CreateMeta(a, dim, NamesFromFlag(a.get("attrs")));
  std::error_code ec;
  fs::create_directories(dir, ec);
  if (ec) Fail("create_directories: " + ec.message());
  Check(WriteMeta(dir, m), "write meta");
  auto db = OpenDb(dir, m, SyncPolicy::EveryRecord);  // validates the options, creates WAL
  std::printf("created %s dim=%u attrs=%zu\n", dir.c_str(), m.dim, m.attrs.size());
  return 0;
}

std::vector<AttrValue> ParseAttrAssignments(const Args& a, const CliMeta& m) {
  std::vector<AttrValue> out;
  auto it = a.kv.find("attr");
  if (it == a.kv.end()) return out;
  for (const auto& group : it->second)
    for (const auto& kv : Split(group, ',')) {
      const auto eq = kv.find('=');
      if (eq == std::string::npos) Usage("--attr expects name=value, got '" + kv + "'");
      const std::string name = kv.substr(0, eq);
      auto pos = std::find(m.attrs.begin(), m.attrs.end(), name);
      if (pos == m.attrs.end()) Usage("unknown attribute '" + name + "'");
      const uint64_t v = ParseU64(kv.substr(eq + 1), "--attr value");
      if (v > UINT32_MAX) Usage("attribute value too large");
      out.push_back({static_cast<AttrId>(pos - m.attrs.begin()), static_cast<uint32_t>(v)});
    }
  return out;
}

int CmdInsert(const Args& a) {
  const std::string dir = a.need("dir");
  CliMeta m = LoadMeta(dir);
  std::vector<float> v = ParseVec(a.need("vec"));
  if (v.size() != m.dim)
    Fail("vector has " + std::to_string(v.size()) + " components, dim is " + std::to_string(m.dim));
  Normalize(m, v.data());
  auto attrs = ParseAttrAssignments(a, m);
  auto db = OpenDb(dir, m, SyncPolicy::EveryRecord);
  Check(db->Insert(ParseU64(a.need("id"), "--id"), v, attrs), "insert");
  std::printf("inserted id=%s\n", a.get("id").c_str());
  return 0;
}

int CmdLoad(const Args& a) {
  const std::string dir = a.need("dir");
  const std::string file = a.has("file") ? a.get("file") : a.need("fvecs");
  io::FloatVecs vs;
  io::IntVecs attr_rows;
  std::string err;
  if (!io::read_fvecs(file, &vs, &err,
                      a.has("limit") ? ParseU64(a.get("limit"), "--limit")
                                     : std::numeric_limits<size_t>::max()))
    Fail(err);
  const bool has_attrs = a.has("attrs");
  if (has_attrs) {
    if (!io::read_ivecs(a.get("attrs"), &attr_rows, &err, vs.n)) Fail(err);
    if (attr_rows.n < vs.n) Fail("attrs file has fewer rows than the vectors file");
  }
  CliMeta m;
  if (MetaExists(dir)) {
    m = LoadMeta(dir);
    if (m.dim != vs.dim)
      Fail("file dim " + std::to_string(vs.dim) + " != db dim " + std::to_string(m.dim));
  } else {
    std::vector<std::string> names = NamesFromFlag(a.get("attr-names"));
    if (has_attrs && names.empty())
      for (uint32_t i = 0; i < attr_rows.dim; ++i) names.push_back("attr" + std::to_string(i));
    m = CreateMeta(a, vs.dim, names);
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) Fail("create_directories: " + ec.message());
    Check(WriteMeta(dir, m), "write meta");
  }
  if (has_attrs && attr_rows.dim != m.attrs.size())
    Fail("attrs file has " + std::to_string(attr_rows.dim) + " columns, schema has " +
         std::to_string(m.attrs.size()));
  const uint64_t first_id = a.has("first-id") ? ParseU64(a.get("first-id"), "--first-id") : 0;

  auto db = OpenDb(dir, m, SyncPolicy::None);
  std::vector<float> buf(m.dim);
  std::vector<AttrValue> av(m.attrs.size());
  for (size_t i = 0; i < vs.n; ++i) {
    std::copy(vs.row(i), vs.row(i) + m.dim, buf.begin());
    Normalize(m, buf.data());
    if (has_attrs)
      for (size_t j = 0; j < av.size(); ++j) {
        const int32_t x = attr_rows.row(i)[j];
        if (x < 0) Fail("negative attribute value at row " + std::to_string(i));
        av[j] = {static_cast<AttrId>(j), static_cast<uint32_t>(x)};
      }
    Check(db->Insert(first_id + i, buf,
                     has_attrs ? std::span<const AttrValue>(av) : std::span<const AttrValue>()),
          ("insert row " + std::to_string(i)).c_str());
    if ((i + 1) % 100000 == 0) std::fprintf(stderr, "loaded %zu / %zu\n", i + 1, vs.n);
  }
  Check(db->Checkpoint(), "checkpoint");  // the bulk load is durable only from here
  std::printf("loaded %zu vectors, checkpointed\n", vs.n);
  return 0;
}

Strategy ParseStrategy(const std::string& s) {
  if (s == "auto") return Strategy::Auto;
  if (s == "pre") return Strategy::Pre;
  if (s == "post") return Strategy::Post;
  if (s == "strict") return Strategy::TraverseStrict;
  if (s == "permissive") return Strategy::TraversePermissive;
  Usage("--strategy must be auto, pre, post, strict or permissive");
}

int CmdSearch(const Args& a) {
  const std::string dir = a.need("dir");
  CliMeta m = LoadMeta(dir);
  std::vector<float> q;
  if (a.has("vec")) {
    q = ParseVec(a.get("vec"));
  } else if (a.has("query-file")) {
    io::FloatVecs qs;
    std::string err;
    if (!io::read_fvecs(a.get("query-file"), &qs, &err)) Fail(err);
    const uint64_t row = a.has("row") ? ParseU64(a.get("row"), "--row") : 0;
    if (row >= qs.n) Fail("--row out of range");
    q.assign(qs.row(row), qs.row(row) + qs.dim);
  } else {
    Usage("need --vec or --query-file");
  }
  if (q.size() != m.dim)
    Fail("query has " + std::to_string(q.size()) + " components, dim is " + std::to_string(m.dim));
  Normalize(m, q.data());
  Schema schema;
  schema.attrs = m.attrs;
  auto fr = ParseFilter(a.get("filter"), schema);
  if (is_error(fr)) Fail(std::get<Status>(fr).message());
  const FilterExpr filter = std::get<FilterExpr>(std::move(fr));
  const size_t k = a.has("k") ? ParseU64(a.get("k"), "--k") : 10;
  const Strategy strat = ParseStrategy(a.get("strategy", "auto"));

  auto db = OpenDb(dir, m, SyncPolicy::EveryRecord);
  SearchStats st;
  auto r = db->Search(q, k, filter, strat, &st);
  if (is_error(r)) Fail("search: " + std::get<Status>(r).ToString());
  for (const auto& [id, d] : std::get<std::vector<std::pair<VecId, float>>>(r))
    std::printf("%llu\t%g\n", static_cast<unsigned long long>(id), static_cast<double>(d));
  std::fprintf(stderr, "strategy=%s chosen=%s dist_comps=%llu hops=%llu visited=%llu fallback=%d\n",
               a.get("strategy", "auto").c_str(),
               st.strategy == Strategy::Auto ? "none" : strategy_name(st.strategy),
               static_cast<unsigned long long>(st.dist_comps),
               static_cast<unsigned long long>(st.hops),
               static_cast<unsigned long long>(st.visited), st.fallback ? 1 : 0);
  return 0;
}

int CmdDelete(const Args& a) {
  const std::string dir = a.need("dir");
  CliMeta m = LoadMeta(dir);
  auto db = OpenDb(dir, m, SyncPolicy::EveryRecord);
  Check(db->Remove(ParseU64(a.need("id"), "--id")), "delete");
  std::printf("deleted id=%s\n", a.get("id").c_str());
  return 0;
}

int CmdCheckpoint(const Args& a, bool compact) {
  const std::string dir = a.need("dir");
  CliMeta m = LoadMeta(dir);
  auto db = OpenDb(dir, m, SyncPolicy::EveryRecord);
  if (compact) Check(db->Compact(), "compact");
  Check(db->Checkpoint(), "checkpoint");
  std::printf("%s ok\n", compact ? "compact + checkpoint" : "checkpoint");
  return 0;
}

int CmdStats(const Args& a) {
  const std::string dir = a.need("dir");
  CliMeta m = LoadMeta(dir);
  static const char* kMetric[] = {"l2", "ip", "cosine"};
  std::printf("dir      %s\ndim      %u\nmetric   %s\nM        %u (M0 %u)\nefc      %u\nattrs    ",
              dir.c_str(), m.dim, kMetric[m.metric], m.M, m.M0, m.efc);
  for (size_t i = 0; i < m.attrs.size(); ++i) std::printf("%s%s", i ? "," : "", m.attrs[i].c_str());
  std::printf("\n");
  // Counts need the recovered state, so this opens the DB. Settings and files are still printed if
  // that fails (e.g. another process holds the lock), but the exit code is then 1.
  int rc = 0;
  {
    auto r = VecDB::Open(MakeOptions(dir, m, SyncPolicy::EveryRecord));
    if (is_error(r)) {
      std::printf("vectors  unavailable\n");
      std::fprintf(stderr, "vecdb: open: %s\n", std::get<Status>(r).ToString().c_str());
      rc = 1;
    } else {
      const DbStats st = std::get<std::unique_ptr<VecDB>>(r)->stats();
      std::printf("vectors  %llu live, %llu deleted (%.1f%% of %llu graph nodes)\n",
                  static_cast<unsigned long long>(st.live),
                  static_cast<unsigned long long>(st.tombstones), 100.0 * st.tombstone_ratio,
                  static_cast<unsigned long long>(st.nodes));
    }
  }
  std::printf("files:\n");
  std::vector<fs::directory_entry> files;
  for (const auto& e : fs::directory_iterator(dir)) files.push_back(e);
  std::sort(files.begin(), files.end());
  uint64_t total = 0;
  for (const auto& e : files) {
    if (!e.is_regular_file()) continue;
    const auto sz = static_cast<uint64_t>(e.file_size());
    total += sz;
    std::printf("  %-40s %llu\n", e.path().filename().string().c_str(),
                static_cast<unsigned long long>(sz));
  }
  std::printf("total bytes %llu\n", static_cast<unsigned long long>(total));
  return rc;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) Usage("missing subcommand");
  const std::string cmd = argv[1];
  const Args a = ParseArgs(argc, argv, 2);
  if (cmd == "create") return CmdCreate(a);
  if (cmd == "insert") return CmdInsert(a);
  if (cmd == "load-fvecs" || cmd == "build") return CmdLoad(a);
  if (cmd == "search") return CmdSearch(a);
  if (cmd == "delete") return CmdDelete(a);
  if (cmd == "checkpoint") return CmdCheckpoint(a, false);
  if (cmd == "compact") return CmdCheckpoint(a, true);
  if (cmd == "stats") return CmdStats(a);
  Usage("unknown subcommand '" + cmd + "'");
}
