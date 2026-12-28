// vecdb: command line over VecDB. `vecdb --help` prints kHelp below.
//
// The engine keeps the settings of a database in its directory, so only `create` and a first load
// take them. Bulk load opens with SyncPolicy::None and checkpoints once at the end: until then it
// is not durable.
// Exit code: 0 ok, 1 operation failed, 2 usage error.
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <map>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <vector>

#include "io/vecs.h"
#include "meta/filter_parse.h"
#include "vecdb/db.h"
#include "vecdb/version.h"

using namespace vecdb;
namespace fs = std::filesystem;

namespace {

constexpr char kHelp[] = R"(vecdb: a filtered vector database, one directory per database

Create and fill
  vecdb create --dir D --dim N [--attrs a,b,c] [--metric l2|ip|cosine] [--M 16] [--efc 200]
  vecdb insert --dir D --id ID --vec "x,y,..." [--attr a=1 --attr b=2]
  vecdb load   --dir D --file F.fvecs [--attrs F.ivecs] [--first-id 0] [--limit N]
               creates the database if D has none; then also takes --attr-names a,b,c,
               --metric, --M and --efc

Search
  vecdb search --dir D (--vec "x,y,..." | --query-file Q.fvecs [--row 0]) [--k 10]
               [--filter "category = 3 AND day BETWEEN 1 AND 7"]
               [--strategy auto|pre|post|strict|permissive] [--ef 100]
               prints id<TAB>distance, nearest first; what the search did goes to stderr

Maintain
  vecdb delete     --dir D --id ID
  vecdb stats      --dir D      settings, vector counts, files
  vecdb checkpoint --dir D      write a snapshot, so the next open is fast
  vecdb compact    --dir D      also drop deleted vectors from the index
  vecdb backup     --dir D --to E   copy the last checkpoint to the new directory E; works while
                                    another program has D open, and leaves D alone

  vecdb --help | --version

Filters: = != < <= > >=, IN [1, 2], BETWEEN 1 AND 5, AND, OR, NOT, parentheses. Attribute values are
integers from 0 to 4294967295. Exit code: 0 ok, 1 the operation failed, 2 wrong usage.
)";

[[noreturn]] void Usage(const std::string& m) {
  std::fprintf(stderr, "vecdb: %s\nRun 'vecdb --help' for the commands and their flags.\n",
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

Metric ParseMetric(const std::string& s) {
  if (s == "l2") return Metric::L2;
  if (s == "ip") return Metric::InnerProduct;
  if (s == "cosine") return Metric::Cosine;
  Usage("--metric must be l2, ip or cosine");
}

uint32_t ParseU32(const std::string& s, const char* what) {
  const uint64_t v = ParseU64(s, what);
  if (v > UINT32_MAX) Usage(std::string(what) + " is too large: " + s);
  return static_cast<uint32_t>(v);
}

// Opens the database in o.dir (o.dim = 0: it must exist) or ends the program.
std::unique_ptr<VecDB> OpenDb(const Options& o) {
  auto r = VecDB::Open(o);
  if (is_error(r)) Fail("open: " + std::get<Status>(r).ToString());
  return std::get<std::unique_ptr<VecDB>>(std::move(r));
}
std::unique_ptr<VecDB> OpenExisting(const Args& a) {
  Options o;
  o.dir = a.need("dir");
  return OpenDb(o);
}

bool Exists(const std::string& dir) {
  auto r = VecDB::ReadSettings(dir);
  return !is_error(r) || std::get<Status>(r).code() != Status::Code::kNotFound;
}

Options NewDbOptions(const Args& a, const std::string& dir, uint32_t dim,
                     const std::vector<std::string>& attrs) {
  Options o;
  o.dir = dir;
  o.dim = dim;
  o.schema.attrs = attrs;
  if (a.has("metric")) o.metric = ParseMetric(a.get("metric"));
  if (a.has("M")) {
    o.hnsw.M = ParseU32(a.get("M"), "--M");
    if (o.hnsw.M < 2 || o.hnsw.M > 1024) Usage("--M must be in 2..1024");
    o.hnsw.M0 = 2 * o.hnsw.M;
  }
  if (a.has("efc")) o.hnsw.ef_construction = ParseU32(a.get("efc"), "--efc");
  if (o.hnsw.ef_construction < 1) Usage("--efc must be >= 1");
  return o;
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
  const uint32_t dim = ParseU32(a.need("dim"), "--dim");
  if (dim == 0) Usage("--dim must be > 0");
  // 1.0.1 or older may have left a log without settings: then this records them, after Open has
  // compared them with the log.
  auto r = VecDB::ReadSettings(dir);
  const auto code = is_error(r) ? std::get<Status>(r).code() : Status::Code::kOk;
  if (code != Status::Code::kNotFound && code != Status::Code::kInvalidArgument)
    Fail(dir + " already holds a database");
  auto db = OpenDb(NewDbOptions(a, dir, dim, NamesFromFlag(a.get("attrs"))));
  std::printf("created %s dim=%u attrs=%zu\n", dir.c_str(), dim,
              db->settings().schema.attrs.size());
  return 0;
}

std::vector<AttrValue> ParseAttrAssignments(const Args& a, const Schema& schema) {
  std::vector<AttrValue> out;
  auto it = a.kv.find("attr");
  if (it == a.kv.end()) return out;
  for (const auto& group : it->second)
    for (const auto& kv : Split(group, ',')) {
      const auto eq = kv.find('=');
      if (eq == std::string::npos) Usage("--attr expects name=value, got '" + kv + "'");
      const std::string name = kv.substr(0, eq);
      auto pos = std::find(schema.attrs.begin(), schema.attrs.end(), name);
      if (pos == schema.attrs.end()) Usage("unknown attribute '" + name + "'");
      const uint64_t v = ParseU64(kv.substr(eq + 1), "--attr value");
      if (v > UINT32_MAX) Usage("attribute value too large");
      out.push_back({static_cast<AttrId>(pos - schema.attrs.begin()), static_cast<uint32_t>(v)});
    }
  std::sort(out.begin(), out.end(),  // the engine wants ascending ids
            [](const AttrValue& x, const AttrValue& y) { return x.attr < y.attr; });
  return out;
}

int CmdInsert(const Args& a) {
  const uint64_t id = ParseU64(a.need("id"), "--id");
  const std::vector<float> v = ParseVec(a.need("vec"));
  auto db = OpenExisting(a);
  const uint32_t dim = db->settings().dim;
  if (v.size() != dim)
    Fail("vector has " + std::to_string(v.size()) + " components, dim is " + std::to_string(dim));
  Check(db->Insert(id, v, ParseAttrAssignments(a, db->settings().schema)), "insert");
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
  Options o;
  o.dir = dir;
  if (!Exists(dir)) {
    std::vector<std::string> names = NamesFromFlag(a.get("attr-names"));
    if (has_attrs && names.empty())
      for (uint32_t i = 0; i < attr_rows.dim; ++i) names.push_back("attr" + std::to_string(i));
    if (has_attrs && attr_rows.dim != names.size())
      Fail("attrs file has " + std::to_string(attr_rows.dim) + " columns, --attr-names gives " +
           std::to_string(names.size()));
    o = NewDbOptions(a, dir, vs.dim, names);
  }
  o.sync = SyncPolicy::None;
  o.checkpoint_every = 0;  // one checkpoint at the end is enough
  auto db = OpenDb(o);
  const uint32_t dim = db->settings().dim;
  const size_t n_attrs = db->settings().schema.attrs.size();
  if (dim != vs.dim)
    Fail("file dim " + std::to_string(vs.dim) + " != db dim " + std::to_string(dim));
  if (has_attrs && attr_rows.dim != n_attrs)
    Fail("attrs file has " + std::to_string(attr_rows.dim) + " columns, schema has " +
         std::to_string(n_attrs));
  const uint64_t first_id = a.has("first-id") ? ParseU64(a.get("first-id"), "--first-id") : 0;

  std::vector<AttrValue> av(n_attrs);
  for (size_t i = 0; i < vs.n; ++i) {
    if (has_attrs)
      for (size_t j = 0; j < av.size(); ++j) {
        const int32_t x = attr_rows.row(i)[j];
        if (x < 0) Fail("negative attribute value at row " + std::to_string(i));
        av[j] = {static_cast<AttrId>(j), static_cast<uint32_t>(x)};
      }
    Check(db->Insert(first_id + i, std::span<const float>(vs.row(i), dim),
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
  const uint64_t k = a.has("k") ? ParseU64(a.get("k"), "--k") : 10;
  const Strategy strat = ParseStrategy(a.get("strategy", "auto"));
  const uint32_t ef = a.has("ef") ? ParseU32(a.get("ef"), "--ef") : 0;
  auto db = OpenExisting(a);
  const uint32_t dim = db->settings().dim;
  if (q.size() != dim)
    Fail("query has " + std::to_string(q.size()) + " components, dim is " + std::to_string(dim));
  auto fr = ParseFilter(a.get("filter"), db->settings().schema);
  if (is_error(fr)) Fail(std::get<Status>(fr).message());
  const FilterExpr filter = std::get<FilterExpr>(std::move(fr));

  SearchStats st;
  auto r = db->Search(q, k, filter, strat, &st, ef);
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
  const uint64_t id = ParseU64(a.need("id"), "--id");
  auto db = OpenExisting(a);
  Check(db->Remove(id), "delete");
  std::printf("deleted id=%s\n", a.get("id").c_str());
  return 0;
}

int CmdCheckpoint(const Args& a, bool compact) {
  auto db = OpenExisting(a);
  if (compact) Check(db->Compact(), "compact");
  Check(db->Checkpoint(), "checkpoint");
  std::printf("%s ok\n", compact ? "compact + checkpoint" : "checkpoint");
  return 0;
}

// A snapshot is complete once it has its final name, and nothing changes it afterwards, so it can
// be copied without the lock. Retention may delete it meanwhile: then the next newer one is used.
int CmdBackup(const Args& a) {
  const std::string dir = a.need("dir"), to = a.need("to");
  auto rs = VecDB::ReadSettings(dir);
  if (is_error(rs)) Fail(std::get<Status>(rs).ToString());
  std::error_code ec;
  if (fs::exists(to, ec)) Fail(to + " already exists");
  if (!fs::create_directories(to, ec)) Fail("cannot create " + to + ": " + ec.message());
  std::string snap;
  for (int attempt = 0; attempt < 5 && snap.empty(); ++attempt) {
    std::string newest;
    for (const auto& e : fs::directory_iterator(dir)) {
      const std::string n = e.path().filename().string();
      if (n.rfind("snap-", 0) == 0 && n.ends_with(".bin")) newest = std::max(newest, n);
    }
    if (newest.empty()) break;
    if (fs::copy_file(fs::path(dir) / newest, fs::path(to) / newest,
                      fs::copy_options::overwrite_existing, ec))
      snap = newest;
  }
  if (snap.empty()) {
    fs::remove_all(to, ec);
    Fail("no snapshot in " + dir + " to copy: run 'vecdb checkpoint' first");
  }
  if (fs::exists(fs::path(dir) / "vecdb.meta"))
    fs::copy_file(fs::path(dir) / "vecdb.meta", fs::path(to) / "vecdb.meta");
  Options o;  // opening it checks every checksum
  o.dir = to;
  const DbStats st = OpenDb(o)->stats();
  std::printf("backed up %llu vectors, as of the last checkpoint, to %s\n",
              static_cast<unsigned long long>(st.live), to.c_str());
  return 0;
}

int CmdStats(const Args& a) {
  const std::string dir = a.need("dir");
  auto rs = VecDB::ReadSettings(dir);
  if (is_error(rs)) Fail(std::get<Status>(rs).ToString());
  const Settings m = std::get<Settings>(std::move(rs));
  std::printf("dir      %s\ndim      %u\nmetric   %s\nM        %u (M0 %u)\nefc      %u\nattrs    ",
              dir.c_str(), m.dim, metric_name(m.metric), m.hnsw.M, m.hnsw.M0,
              m.hnsw.ef_construction);
  for (size_t i = 0; i < m.schema.attrs.size(); ++i)
    std::printf("%s%s", i ? "," : "", m.schema.attrs[i].c_str());
  std::printf("\n");
  // Counts need the recovered state, so this opens the DB. Settings and files are still printed if
  // that fails (e.g. another process holds the lock), but the exit code is then 1.
  int rc = 0;
  {
    Options o;
    o.dir = dir;
    auto r = VecDB::Open(o);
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
  if (cmd == "--help" || cmd == "-h" || cmd == "help") {
    std::fputs(kHelp, stdout);
    return 0;
  }
  if (cmd == "--version" || cmd == "version") {
    std::printf("vecdb %s\n", version());
    return 0;
  }
  for (int i = 2; i < argc; ++i)
    if (std::string(argv[i]) == "--help") {
      std::fputs(kHelp, stdout);
      return 0;
    }
  const Args a = ParseArgs(argc, argv, 2);
  // A misspelled --filter must not turn into a search without a filter.
  static const std::map<std::string, std::set<std::string>> kFlags = {
      {"create", {"dir", "dim", "attrs", "metric", "M", "efc"}},
      {"insert", {"dir", "id", "vec", "attr"}},
      {"load",
       {"dir", "file", "fvecs", "attrs", "attr-names", "metric", "M", "efc", "first-id", "limit"}},
      {"search", {"dir", "vec", "query-file", "row", "k", "filter", "strategy", "ef"}},
      {"delete", {"dir", "id"}},
      {"stats", {"dir"}},
      {"checkpoint", {"dir"}},
      {"compact", {"dir"}},
      {"backup", {"dir", "to"}}};
  const auto known = kFlags.find(cmd == "load-fvecs" || cmd == "build" ? "load" : cmd);
  if (known == kFlags.end()) Usage("unknown subcommand '" + cmd + "'");
  for (const auto& [flag, values] : a.kv)
    if (!known->second.count(flag)) Usage(cmd + " has no flag --" + flag);
  if (cmd == "create") return CmdCreate(a);
  if (cmd == "insert") return CmdInsert(a);
  if (cmd == "load" || cmd == "load-fvecs" || cmd == "build") return CmdLoad(a);
  if (cmd == "search") return CmdSearch(a);
  if (cmd == "delete") return CmdDelete(a);
  if (cmd == "checkpoint") return CmdCheckpoint(a, false);
  if (cmd == "compact") return CmdCheckpoint(a, true);
  if (cmd == "stats") return CmdStats(a);
  if (cmd == "backup") return CmdBackup(a);
  Usage("unknown subcommand '" + cmd + "'");
}
