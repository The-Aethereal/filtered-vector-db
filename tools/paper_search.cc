// paper_search: filtered arXiv paper search demo on top of VecDB.
//
//   paper_search --build --data DIR --db DBDIR [--attrs category,year,month,cluster]
//                [--metric cosine|l2|ip]
//   paper_search --db DBDIR --data DIR [--query-fvecs F] [--k 10] [--strategy
//   auto|pre|post|strict|perm]
//       REPL commands (one per line):
//         q N [filters]      use row N of --query-fvecs as the query
//         v [filters]        read dim floats from the next line (an embedding made in python)
//         help | quit
//   paper_search --db DBDIR --data DIR --stdin-query --filter "category=cs.LG year>=2020"
//   [--compare]
//       one-shot: read dim floats from stdin, print results (used by scripts/arxiv/ask.py).
//   paper_search --db DBDIR --data DIR --eval [--strategy S]
//       recall@10 and latency of DATA/query.fvecs for every filter in DATA/gt/filters.tsv, against
//       the exact ground truth written by scripts/arxiv/gt.py (one markdown row per filter).
//
// DATA holds base.fvecs, attrs.ivecs (one column per --attrs name), ids.tsv ("id<TAB>title") and
// vocab.tsv ("attr<TAB>name<TAB>id", optional). Filter syntax: name=V, name=V1,V2, name>=N, >, <=,
// <, name!=V; terms are AND-ed. V is looked up in vocab.tsv, else parsed as an integer.
// Every result shows the strategy that ran (the planner's choice under auto), from SearchStats.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "io/vecs.h"
#include "vecdb/db.h"

using namespace vecdb;

namespace {

[[noreturn]] void die(const std::string& m) {
  std::fprintf(stderr, "paper_search: %s\n", m.c_str());
  std::exit(2);
}

std::vector<std::string> split(const std::string& s, char sep) {
  std::vector<std::string> out;
  std::string cur;
  std::istringstream is(s);
  while (std::getline(is, cur, sep)) out.push_back(cur);
  return out;
}

struct Config {
  uint32_t dim = 0;
  Metric metric = Metric::Cosine;
  std::vector<std::string> attrs;
};

Metric parse_metric(const std::string& s) {
  if (s == "l2") return Metric::L2;
  if (s == "ip") return Metric::InnerProduct;
  if (s == "cosine") return Metric::Cosine;
  die("unknown metric " + s);
}

std::string metric_name(Metric m) {
  return m == Metric::L2 ? "l2" : m == Metric::InnerProduct ? "ip" : "cosine";
}

void write_cfg(const std::string& db, const Config& c) {
  std::ofstream f(db + "/paper_search.cfg");
  std::string a;
  for (const auto& n : c.attrs) a += (a.empty() ? "" : ",") + n;
  f << "dim=" << c.dim << "\nmetric=" << metric_name(c.metric) << "\nattrs=" << a << "\n";
  if (!f) die("cannot write " + db + "/paper_search.cfg");
}

Config read_cfg(const std::string& db) {
  std::ifstream f(db + "/paper_search.cfg");
  if (!f) die("cannot read " + db + "/paper_search.cfg (run --build first)");
  Config c;
  std::string line;
  while (std::getline(f, line)) {
    const auto eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
    if (k == "dim") c.dim = static_cast<uint32_t>(std::stoul(v));
    if (k == "metric") c.metric = parse_metric(v);
    if (k == "attrs") c.attrs = split(v, ',');
  }
  if (c.dim == 0 || c.attrs.empty()) die("bad paper_search.cfg");
  return c;
}

std::unique_ptr<VecDB> open_db(const std::string& dir, const Config& c,
                               SyncPolicy sync = SyncPolicy::EveryRecord) {
  Options o;
  o.dir = dir;
  o.dim = c.dim;
  o.schema.attrs = c.attrs;
  o.metric = c.metric;
  o.sync = sync;
  auto r = VecDB::Open(o);
  if (is_error(r)) die("Open: " + std::get<Status>(r).ToString());
  return std::get<std::unique_ptr<VecDB>>(std::move(r));
}

double ms_since(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

int build(const std::string& data, const std::string& db, Config c) {
  io::FloatVecs base;
  io::IntVecs attrs;
  std::string err;
  if (!io::read_fvecs(data + "/base.fvecs", &base, &err)) die(err);
  if (!io::read_ivecs(data + "/attrs.ivecs", &attrs, &err)) die(err);
  if (attrs.n != base.n) die("attrs.ivecs and base.fvecs have different row counts");
  if (attrs.dim != c.attrs.size())
    die("attrs.ivecs has " + std::to_string(attrs.dim) + " columns but --attrs names " +
        std::to_string(c.attrs.size()));
  c.dim = base.dim;
  std::filesystem::create_directories(db);
  const auto t0 = std::chrono::steady_clock::now();
  auto vdb = open_db(db, c, SyncPolicy::None);  // bulk load: durable from the checkpoint below
  std::vector<AttrValue> av(attrs.dim);
  for (size_t i = 0; i < base.n; ++i) {
    for (uint32_t a = 0; a < attrs.dim; ++a)
      av[a] = {static_cast<AttrId>(a), static_cast<uint32_t>(attrs.row(i)[a])};
    Status s = vdb->Insert(i, std::span<const float>(base.row(i), base.dim), av);
    if (!s.ok()) die("Insert " + std::to_string(i) + ": " + s.ToString());
    if ((i + 1) % 20000 == 0) std::fprintf(stderr, "inserted %zu / %zu\n", i + 1, base.n);
  }
  Status s = vdb->Checkpoint();
  if (!s.ok()) die("Checkpoint: " + s.ToString());
  write_cfg(db, c);
  std::printf("built %zu papers, dim %u, attrs=%zu, into %s in %.1f s\n", base.n, base.dim,
              c.attrs.size(), db.c_str(), ms_since(t0) / 1000.0);
  return 0;
}

struct Vocab {
  std::map<std::pair<std::string, std::string>, uint32_t> ids;
  std::map<std::pair<std::string, uint32_t>, std::string> names;
};

Vocab load_vocab(const std::string& path) {
  Vocab v;
  std::ifstream f(path);
  std::string line;
  while (std::getline(f, line)) {
    auto p = split(line, '\t');
    if (p.size() < 3 || p[0].empty() || p[0][0] == '#') continue;
    const auto id = static_cast<uint32_t>(std::stoul(p[2]));
    v.ids[{p[0], p[1]}] = id;
    v.names[{p[0], id}] = p[1];
  }
  return v;
}

std::unordered_map<uint64_t, std::string> load_titles(const std::string& path) {
  std::unordered_map<uint64_t, std::string> t;
  std::ifstream f(path);
  if (!f) die("cannot read " + path);
  std::string line;
  while (std::getline(f, line)) {
    const auto tab = line.find('\t');
    if (tab == std::string::npos) continue;
    char* end = nullptr;
    const uint64_t id = std::strtoull(line.c_str(), &end, 10);
    if (end == line.c_str()) continue;  // header row
    t[id] = line.substr(tab + 1);
  }
  return t;
}

bool parse_value(const Vocab& voc, const std::string& attr, const std::string& s, uint32_t* out) {
  auto it = voc.ids.find({attr, s});
  if (it != voc.ids.end()) return *out = it->second, true;
  if (s.empty() || s.find_first_not_of("0123456789") != std::string::npos) return false;
  *out = static_cast<uint32_t>(std::stoul(s));
  return true;
}

FilterExpr make_not(FilterExpr e) {
  auto n = std::make_shared<Not>();
  n->kid = std::move(e);
  return n;
}

// Parses "category=cs.LG,cs.CV year>=2020" into an AND of leaves. Returns false + *err on error.
bool parse_filter(const std::string& text, const Config& c, const Vocab& voc, FilterExpr* out,
                  std::string* err) {
  auto kids = std::make_shared<And>();
  std::istringstream is(text);
  std::string tok;
  while (is >> tok) {
    size_t pos = tok.find_first_of("=<>!");
    if (pos == std::string::npos || pos == 0) return *err = "bad term '" + tok + "'", false;
    const std::string name = tok.substr(0, pos);
    std::string op(1, tok[pos]);
    if (pos + 1 < tok.size() && tok[pos + 1] == '=') op += '=';
    const std::string val = tok.substr(pos + op.size());
    auto it = std::find(c.attrs.begin(), c.attrs.end(), name);
    if (it == c.attrs.end()) return *err = "unknown attribute '" + name + "'", false;
    const auto a = static_cast<AttrId>(it - c.attrs.begin());
    std::vector<uint32_t> vs;
    for (const auto& s : split(val, ',')) {
      uint32_t v = 0;
      if (!parse_value(voc, name, s, &v))
        return *err = "unknown value '" + s + "' for " + name, false;
      vs.push_back(v);
    }
    if (vs.empty()) return *err = "empty value in '" + tok + "'", false;
    constexpr uint32_t kMax = 0xFFFFFFFFu;
    FilterExpr e;
    if (op == "=" || op == "!=") {
      e = vs.size() == 1 ? FilterExpr(Eq{a, vs[0]}) : FilterExpr(In{a, vs});
      if (op == "!=") e = make_not(e);
    } else if (vs.size() != 1) {
      return *err = "range needs one value in '" + tok + "'", false;
    } else if (op == ">=") {
      e = Range{a, vs[0], kMax};
    } else if (op == ">") {
      e = Range{a, vs[0] + 1, kMax};
    } else if (op == "<=") {
      e = Range{a, 0, vs[0]};
    } else if (op == "<") {
      if (vs[0] == 0) return *err = "'<0' matches nothing", false;
      e = Range{a, 0, vs[0] - 1};
    } else {
      return *err = "bad operator in '" + tok + "'", false;
    }
    kids->kids.push_back(std::move(e));
  }
  if (kids->kids.empty()) {
    *out = True{};
  } else {
    *out = std::shared_ptr<const And>(kids);
  }
  return true;
}

struct Ctx {
  VecDB* db;
  Config cfg;
  Vocab vocab;
  std::unordered_map<uint64_t, std::string> titles;
  size_t k = 10;
  Strategy strat = Strategy::Auto;
  std::string strat_name = "auto";
};

// "none": no paper passes the filter, so nothing had to run.
const char* chosen_name(const SearchStats& st) {
  return st.strategy == Strategy::Auto ? "none" : strategy_name(st.strategy);
}

// See --eval in the header comment. Queries run one at a time on this thread.
int run_eval(Ctx& c, const std::string& data) {
  io::FloatVecs qs;
  std::string err, line;
  if (!io::read_fvecs(data + "/query.fvecs", &qs, &err)) die(err);
  if (qs.dim != c.cfg.dim) die("query dim differs from the DB dim");
  std::ifstream f(data + "/gt/filters.tsv");
  if (!f) die("cannot read " + data + "/gt/filters.tsv (run scripts/arxiv/gt.py)");
  std::printf(
      "| filter | papers passing | recall@%zu | mean ms | p95 ms | mean DCs | strategies |\n", c.k);
  std::printf("|---|---|---|---|---|---|---|\n");
  while (std::getline(f, line)) {
    const auto tab = line.find('\t');
    if (tab == std::string::npos) continue;
    const std::string name = line.substr(0, tab), text = line.substr(tab + 1);
    io::IntVecs gt, card;
    if (!io::read_ivecs(data + "/gt/" + name + ".ivecs", &gt, &err)) die(err);
    if (!io::read_ivecs(data + "/gt/" + name + "_card.ivecs", &card, &err)) die(err);
    if (gt.dim < c.k || gt.n > qs.n || gt.n == 0 || card.n != gt.n)
      die("gt/" + name + ".ivecs does not match --k or query.fvecs");
    FilterExpr expr;
    if (!parse_filter(text, c.cfg, c.vocab, &expr, &err)) die(name + ": " + err);
    double recall = 0, dcs = 0;
    std::vector<double> ms;
    std::map<std::string, size_t> chosen;
    const size_t want = std::min<size_t>(c.k, static_cast<size_t>(card.row(0)[0]));
    if (want == 0) continue;
    for (size_t i = 0; i < gt.n; ++i) {
      SearchStats st;
      const std::span<const float> q(qs.row(i), qs.dim);
      const auto t0 = std::chrono::steady_clock::now();
      auto r = c.db->Search(q, c.k, expr, c.strat, &st);
      ms.push_back(ms_since(t0));
      if (is_error(r)) die("search: " + std::get<Status>(r).ToString());
      const auto& hits = std::get<std::vector<std::pair<VecId, float>>>(r);
      size_t found = 0;
      for (const auto& h : hits)
        found += static_cast<size_t>(
            std::count(gt.row(i), gt.row(i) + want, static_cast<int32_t>(h.first)));
      recall += static_cast<double>(found) / static_cast<double>(want);
      dcs += static_cast<double>(st.dist_comps);
      ++chosen[std::string(chosen_name(st)) + (st.fallback ? "->pre" : "")];
    }
    double sum = 0;
    for (double x : ms) sum += x;
    std::sort(ms.begin(), ms.end());
    std::string mix;
    for (const auto& [s, cnt] : chosen)
      mix += (mix.empty() ? "" : ", ") + s + " " + std::to_string(cnt);
    const auto n = static_cast<double>(gt.n);
    std::printf("| %s | %d | %.4f | %.3f | %.3f | %.0f | %s |\n",
                text.empty() ? "(none)" : text.c_str(), card.row(0)[0], recall / n, sum / n,
                ms[static_cast<size_t>(0.95 * (n - 1))], dcs / n, mix.c_str());
  }
  return 0;
}

void run_query(Ctx& c, const std::vector<float>& q, const std::string& filter_text) {
  FilterExpr f;
  std::string err;
  if (!parse_filter(filter_text, c.cfg, c.vocab, &f, &err)) {
    std::printf("filter error: %s\n", err.c_str());
    return;
  }
  SearchStats st;
  const auto t0 = std::chrono::steady_clock::now();
  auto r = c.db->Search(q, c.k, f, c.strat, &st);
  const double ms = ms_since(t0);
  if (is_error(r)) {
    std::printf("search error: %s\n", std::get<Status>(r).ToString().c_str());
    return;
  }
  const auto& hits = std::get<std::vector<std::pair<VecId, float>>>(r);
  std::printf("filter: %s\n", filter_text.empty() ? "(none)" : filter_text.c_str());
  std::printf(
      "strategy: %s%s | %.2f ms | dist_comps=%llu hops=%llu%s%s\n", chosen_name(st),
      c.strat == Strategy::Auto ? " (chosen by the planner)" : " (requested)", ms,
      static_cast<unsigned long long>(st.dist_comps), static_cast<unsigned long long>(st.hops),
      st.fallback ? " | fell back to pre-filter" : "", st.budget_hit ? " | budget hit" : "");
  int rank = 1;
  for (const auto& [id, d] : hits) {
    auto it = c.titles.find(id);
    std::printf("%2d. [%.4f] %s (id %llu)\n", rank++, static_cast<double>(d),
                it == c.titles.end() ? "(no title)" : it->second.c_str(),
                static_cast<unsigned long long>(id));
  }
  if (hits.empty()) std::printf("(no results)\n");
}

bool read_floats(std::istream& in, uint32_t dim, std::vector<float>* q) {
  q->assign(dim, 0.f);
  for (uint32_t i = 0; i < dim; ++i)
    if (!(in >> (*q)[i])) return false;
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  std::string data, db, qfile, filter, attrs = "category,year,month,cluster", metric = "cosine",
                                       strategy = "auto";
  bool do_build = false, stdin_query = false, compare = false, eval = false;
  size_t k = 10;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--build") {
      do_build = true;
      continue;
    }
    if (a == "--stdin-query") {
      stdin_query = true;
      continue;
    }
    if (a == "--eval") {
      eval = true;
      continue;
    }
    if (a == "--compare") {
      compare = true;
      continue;
    }
    if (i + 1 >= argc) die("missing value for " + a);
    const std::string v = argv[++i];
    if (a == "--data")
      data = v;
    else if (a == "--db")
      db = v;
    else if (a == "--query-fvecs")
      qfile = v;
    else if (a == "--filter")
      filter = v;
    else if (a == "--attrs")
      attrs = v;
    else if (a == "--metric")
      metric = v;
    else if (a == "--strategy")
      strategy = v;
    else if (a == "--k")
      k = std::stoul(v);
    else
      die("unknown flag " + a);
  }
  if (data.empty() || db.empty()) die("--data and --db are required");

  if (do_build) {
    Config c;
    c.attrs = split(attrs, ',');
    c.metric = parse_metric(metric);
    return build(data, db, c);
  }

  Ctx c;
  c.cfg = read_cfg(db);
  c.vocab = load_vocab(data + "/vocab.tsv");
  c.titles = load_titles(data + "/ids.tsv");
  c.k = k;
  const std::map<std::string, Strategy> sm = {{"auto", Strategy::Auto},
                                              {"pre", Strategy::Pre},
                                              {"post", Strategy::Post},
                                              {"strict", Strategy::TraverseStrict},
                                              {"perm", Strategy::TraversePermissive}};
  auto sit = sm.find(strategy);
  if (sit == sm.end()) die("unknown strategy " + strategy);
  c.strat = sit->second;
  c.strat_name = strategy;
  auto vdb = open_db(db, c.cfg);
  c.db = vdb.get();

  if (eval) return run_eval(c, data);

  std::vector<float> q;
  if (stdin_query) {
    if (!read_floats(std::cin, c.cfg.dim, &q))
      die("expected " + std::to_string(c.cfg.dim) + " floats on stdin");
    if (compare) {
      std::printf("--- without filter ---\n");
      run_query(c, q, "");
    }
    std::printf("--- with filter ---\n");
    run_query(c, q, filter);
    return 0;
  }

  io::FloatVecs qs;
  if (!qfile.empty()) {
    std::string err;
    if (!io::read_fvecs(qfile, &qs, &err)) die(err);
    if (qs.dim != c.cfg.dim) die("query dim differs from the DB dim");
  }
  std::string line;
  std::printf("paper_search ready (%zu titles). type 'help' for commands.\n> ", c.titles.size());
  std::fflush(stdout);
  while (std::getline(std::cin, line)) {
    std::istringstream is(line);
    std::string cmd;
    is >> cmd;
    std::string rest;
    if (cmd == "q") {
      size_t n = 0;
      if (!(is >> n) || n >= qs.n) {
        std::printf("usage: q N [filters]  (needs --query-fvecs; %zu rows)\n", qs.n);
      } else {
        std::getline(is, rest);
        run_query(c, std::vector<float>(qs.row(n), qs.row(n) + qs.dim), rest);
      }
    } else if (cmd == "v") {
      std::getline(is, rest);
      std::string floats;
      std::getline(std::cin, floats);
      std::istringstream fs(floats);
      if (!read_floats(fs, c.cfg.dim, &q))
        std::printf("need %u floats on the next line\n", c.cfg.dim);
      else
        run_query(c, q, rest);
    } else if (cmd == "help") {
      std::printf(
          "q N [filters] | v [filters] (floats on next line) | quit\nfilters e.g. category=cs.LG "
          "year>=2020\n");
    } else if (cmd == "quit" || cmd == "exit") {
      break;
    } else if (!cmd.empty()) {
      std::printf("unknown command '%s'\n", cmd.c_str());
    }
    std::printf("> ");
    std::fflush(stdout);
  }
  return 0;
}
