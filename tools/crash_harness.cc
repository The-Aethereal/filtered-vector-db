// crash_harness: kill -9 crash test for VecDB (Day 10 B).
//
//   crash_harness [--runs N] [--dim D] [--seed S] [--dir PATH] [--max-ms M] [--min-ms M]
//
// Each run: fork a child that opens a VecDB (SyncPolicy::EveryRecord) in a fresh directory and
// runs a deterministic random workload (insert / batch / remove / checkpoint / compact, and
// automatic checkpoints). Before each operation the
// child writes "B <op> <id>" to a pipe, after the DB acked it "K <op> <id>" (op: I, R, C). The
// parent SIGKILLs the child after a random delay, then reopens the DB in-process and checks:
//   * every acked insert (not removed, not attempted-removed) is present with its exact vector;
//   * every acked remove is absent;
//   * no id that was never attempted exists (0 phantoms); attempted-but-unacked may be either;
//   * Open() succeeds, searches run, and the reopened DB accepts a new insert.
// SIGKILL does not drop data already handed to the OS, so this finds logic bugs, not missing
// fsyncs (that is the power-loss simulator's job).
// Exit code: 0 = no violations, 1 = violations, 2 = usage / I/O error.
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#include "vecdb/db.h"

using namespace vecdb;
namespace fs = std::filesystem;

namespace {

struct Config {
  size_t runs = 20;
  uint32_t dim = 16;
  uint64_t seed = 1;
  std::string dir;
  int max_ms = 400;
  int min_ms = 10;
};

[[noreturn]] void die(const std::string& m) {
  std::fprintf(stderr, "crash_harness: %s\n", m.c_str());
  std::exit(2);
}

uint64_t splitmix(uint64_t& s) {
  uint64_t z = (s += 0x9E3779B97F4A7C15ULL);
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
  return z ^ (z >> 31);
}

// Vector of id under a seed: deterministic, independent of the op sequence.
std::vector<float> vec_of(uint64_t seed, uint64_t id, uint32_t dim) {
  uint64_t s = seed * 0x100000001B3ULL ^ (id + 0x51ED270B);
  std::vector<float> v(dim);
  for (auto& x : v) x = static_cast<float>(splitmix(s) >> 40) / 16777216.0f;
  return v;
}

Options make_options(const Config& c, const std::string& dir) {
  Options o;
  o.dir = dir;
  o.dim = c.dim;
  o.schema.attrs = {"a"};
  o.hnsw.M = 8;
  o.hnsw.M0 = 16;
  o.hnsw.ef_construction = 32;
  o.sync = SyncPolicy::EveryRecord;
  o.checkpoint_every = 150;
  return o;
}

void ack(int fd, char kind, char op, uint64_t id) {
  char buf[64];
  const int n =
      std::snprintf(buf, sizeof buf, "%c %c %llu\n", kind, op, static_cast<unsigned long long>(id));
  // Single small write(2): atomic enough on a pipe, and survives SIGKILL once it returns.
  ssize_t w = ::write(fd, buf, static_cast<size_t>(n));
  (void)w;
}

[[noreturn]] void child_main(const Config& c, const std::string& dir, uint64_t seed, int fd) {
  auto r = VecDB::Open(make_options(c, dir));
  if (is_error(r)) {
    ::dprintf(fd, "X open %s\n", std::get<Status>(r).ToString().c_str());
    _exit(3);
  }
  auto db = std::get<std::unique_ptr<VecDB>>(std::move(r));
  uint64_t rs = seed ^ 0xC0FFEE;
  uint64_t next_id = 0;
  std::vector<uint64_t> live;
  for (uint64_t step = 0; step < 5'000'000; ++step) {
    const uint64_t pick = splitmix(rs) % 100;
    Status st;
    if (pick < 3) {  // two checkpoints for each compaction; both write a snapshot
      ack(fd, 'B', 'C', 0);
      st = pick < 2 ? db->Checkpoint() : db->Compact();
      if (st.ok()) ack(fd, 'K', 'C', 0);
    } else if (pick < 7) {
      const uint64_t n = 2 + splitmix(rs) % 30;
      const AttrValue av{0, static_cast<uint32_t>(n % 7)};
      std::vector<std::vector<float>> vecs;
      for (uint64_t i = 0; i < n; ++i) vecs.push_back(vec_of(seed, next_id + i, c.dim));
      std::vector<InsertItem> items;
      for (uint64_t i = 0; i < n; ++i) {
        ack(fd, 'B', 'I', next_id + i);
        items.push_back({next_id + i, vecs[i], std::span<const AttrValue>(&av, 1)});
      }
      st = db->InsertBatch(items);
      if (st.ok())
        for (uint64_t i = 0; i < n; ++i) {
          ack(fd, 'K', 'I', next_id + i);
          live.push_back(next_id + i);
        }
      next_id += n;
    } else if (pick < 17 && !live.empty()) {
      const size_t idx = splitmix(rs) % live.size();
      const uint64_t id = live[idx];
      ack(fd, 'B', 'R', id);
      st = db->Remove(id);
      if (st.ok()) {
        ack(fd, 'K', 'R', id);
        live[idx] = live.back();
        live.pop_back();
      }
    } else {
      const uint64_t id = next_id++;
      const std::vector<float> v = vec_of(seed, id, c.dim);
      const AttrValue av{0, static_cast<uint32_t>(id % 7)};
      ack(fd, 'B', 'I', id);
      st = db->Insert(id, v, std::span<const AttrValue>(&av, 1));
      if (st.ok()) {
        ack(fd, 'K', 'I', id);
        live.push_back(id);
      }
    }
    if (!st.ok()) {
      ::dprintf(fd, "X op %s\n", st.ToString().c_str());
      _exit(3);
    }
  }
  _exit(0);
}

struct OpState {
  bool ins_attempted = false, ins_acked = false, rem_attempted = false, rem_acked = false;
};

struct RunLog {
  std::map<uint64_t, OpState> ids;
  size_t acked_ops = 0, checkpoints_acked = 0;
  bool ckpt_pending = false;
  std::string child_error;
};

void parse_log(const std::string& data, RunLog* log) {
  size_t pos = 0;
  while (true) {
    const size_t nl = data.find('\n', pos);
    if (nl == std::string::npos) break;  // torn last line: ignore
    const std::string line = data.substr(pos, nl - pos);
    pos = nl + 1;
    if (line.size() >= 2 && line[0] == 'X') {
      log->child_error = line;
      continue;
    }
    char kind = 0, op = 0;
    unsigned long long id = 0;
    if (std::sscanf(line.c_str(), "%c %c %llu", &kind, &op, &id) != 3) continue;
    if (op == 'C') {
      if (kind == 'B')
        log->ckpt_pending = true;
      else {
        log->ckpt_pending = false;
        ++log->checkpoints_acked;
      }
      continue;
    }
    OpState& s = log->ids[id];
    if (kind == 'B') {
      (op == 'I' ? s.ins_attempted : s.rem_attempted) = true;
    } else {
      (op == 'I' ? s.ins_acked : s.rem_acked) = true;
      ++log->acked_ops;
    }
  }
}

// One run; returns the number of violations (messages appended to `msgs`).
size_t verify(const Config& c, const std::string& dir, uint64_t seed, const RunLog& log,
              std::vector<std::string>* msgs) {
  auto fail = [&](std::string m) { msgs->push_back(std::move(m)); };
  auto r = VecDB::Open(make_options(c, dir));
  if (is_error(r)) {
    fail("Open failed: " + std::get<Status>(r).ToString());
    return msgs->size();
  }
  auto db = std::get<std::unique_ptr<VecDB>>(std::move(r));

  uint64_t max_id = 0;
  for (const auto& [id, s] : log.ids) max_id = std::max(max_id, id);
  const size_t k = static_cast<size_t>(max_id) + 64;
  const std::vector<float> q = vec_of(seed ^ 0xABCDEF, 0, c.dim);
  auto all = db->Search(q, k, True{}, Strategy::Pre);  // exact verification
  if (is_error(all)) {
    fail("Search(all) failed: " + std::get<Status>(all).ToString());
    return msgs->size();
  }
  std::set<uint64_t> present;
  for (const auto& [id, d] : std::get<std::vector<std::pair<VecId, float>>>(all)) {
    (void)d;
    present.insert(id);
  }

  for (uint64_t id : present) {
    auto it = log.ids.find(id);
    if (it == log.ids.end() || !it->second.ins_attempted)
      fail("phantom id " + std::to_string(id) + " (never attempted)");
    else if (it->second.rem_acked)
      fail("id " + std::to_string(id) + " present but its remove was acked");
  }
  for (const auto& [id, s] : log.ids) {
    const bool must_exist = s.ins_acked && !s.rem_attempted;
    if (must_exist && !present.count(id)) {
      fail("acked id " + std::to_string(id) + " lost");
      continue;
    }
    if (must_exist) {  // exact vector: its own vector is its nearest neighbour at distance 0
      auto hit = db->Search(vec_of(seed, id, c.dim), 10, True{}, Strategy::Pre);
      bool ok = false;
      if (!is_error(hit)) {
        for (const auto& [hid, d] : std::get<std::vector<std::pair<VecId, float>>>(hit))
          if (hid == id && std::fabs(d) <= 1e-6f) ok = true;
      }
      if (!ok) fail("acked id " + std::to_string(id) + " has a wrong vector or is unreachable");
    }
  }

  // The DB must accept new writes after recovery.
  const uint64_t fresh = max_id + 1'000'000;
  const std::vector<float> v = vec_of(seed, fresh, c.dim);
  const AttrValue av{0, 1};
  Status st = db->Insert(fresh, v, std::span<const AttrValue>(&av, 1));
  if (!st.ok()) fail("post-recovery Insert failed: " + st.ToString());
  return msgs->size();
}

// Runs one child to a random SIGKILL. Returns false on infrastructure error.
bool run_child(const Config& c, const std::string& dir, uint64_t seed, int delay_ms,
               std::string* data, bool* killed) {
  int fds[2];
  if (::pipe(fds) != 0) return false;
  const pid_t pid = ::fork();
  if (pid < 0) return false;
  if (pid == 0) {
    ::close(fds[0]);
    child_main(c, dir, seed, fds[1]);
  }
  ::close(fds[1]);
  using Clock = std::chrono::steady_clock;
  const auto deadline = Clock::now() + std::chrono::milliseconds(delay_ms);
  bool eof = false;
  char buf[4096];
  while (!eof) {
    const auto left =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
    if (left <= 0) break;
    pollfd p{fds[0], POLLIN, 0};
    const int pr = ::poll(&p, 1, static_cast<int>(left));
    if (pr < 0 && errno == EINTR) continue;
    if (pr <= 0) break;
    const ssize_t n = ::read(fds[0], buf, sizeof buf);
    if (n > 0)
      data->append(buf, static_cast<size_t>(n));
    else if (n == 0)
      eof = true;
  }
  *killed = !eof;
  if (!eof) ::kill(pid, SIGKILL);
  int status = 0;
  while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
  }
  // Drain whatever the child wrote before dying (the pipe is closed on its side now).
  while (true) {
    const ssize_t n = ::read(fds[0], buf, sizeof buf);
    if (n > 0)
      data->append(buf, static_cast<size_t>(n));
    else if (n < 0 && errno == EINTR)
      continue;
    else
      break;
  }
  ::close(fds[0]);
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IOLBF, 0);  // line-buffered: progress shows up in logs live
  Config c;
  for (int i = 1; i < argc; ++i) {
    const std::string k = argv[i];
    if (i + 1 >= argc) die("missing value for " + k);
    const std::string v = argv[++i];
    if (k == "--runs")
      c.runs = std::strtoull(v.c_str(), nullptr, 10);
    else if (k == "--dim")
      c.dim = static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 10));
    else if (k == "--seed")
      c.seed = std::strtoull(v.c_str(), nullptr, 10);
    else if (k == "--dir")
      c.dir = v;
    else if (k == "--max-ms")
      c.max_ms = std::atoi(v.c_str());
    else if (k == "--min-ms")
      c.min_ms = std::atoi(v.c_str());
    else
      die("unknown flag " + k);
  }
  if (c.dim == 0) die("--dim must be > 0");
  if (c.max_ms < 1) die("--max-ms must be >= 1");
  c.min_ms = std::clamp(c.min_ms, 0, c.max_ms);

  std::error_code ec;
  const bool own_dir = c.dir.empty();
  if (own_dir) {
    c.dir =
        (fs::temp_directory_path(ec) / ("crash_harness." + std::to_string(::getpid()))).string();
  }
  fs::create_directories(c.dir, ec);
  if (ec) die("cannot create " + c.dir + ": " + ec.message());

  uint64_t rng = c.seed ^ 0x5EED;
  size_t violations = 0, failed_runs = 0, total_acked = 0, total_ckpt = 0, kills_in_ckpt = 0,
         early_exits = 0;
  for (size_t run = 0; run < c.runs; ++run) {
    const uint64_t seed = c.seed * 1'000'003ULL + run;
    const std::string dir = c.dir + "/run-" + std::to_string(run);
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const int span = c.max_ms - c.min_ms + 1;
    const int delay = c.min_ms + static_cast<int>(splitmix(rng) % static_cast<uint64_t>(span));

    std::string data;
    bool killed = false;
    if (!run_child(c, dir, seed, delay, &data, &killed)) die("fork/pipe failed");
    RunLog log;
    parse_log(data, &log);
    if (!killed) ++early_exits;
    if (log.ckpt_pending) ++kills_in_ckpt;
    total_acked += log.acked_ops;
    total_ckpt += log.checkpoints_acked;

    std::vector<std::string> msgs;
    if (!log.child_error.empty()) msgs.push_back("child error: " + log.child_error);
    verify(c, dir, seed, log, &msgs);
    if (!msgs.empty()) {
      ++failed_runs;
      violations += msgs.size();
      std::printf("run %zu FAILED (seed %llu, dim %u, delay %d ms, dir kept: %s)\n", run,
                  static_cast<unsigned long long>(seed), c.dim, delay, dir.c_str());
      for (size_t i = 0; i < msgs.size() && i < 10; ++i) std::printf("  %s\n", msgs[i].c_str());
      if (msgs.size() > 10) std::printf("  ... %zu more\n", msgs.size() - 10);
    } else {
      fs::remove_all(dir, ec);
    }
  }
  if (own_dir && failed_runs == 0) fs::remove_all(c.dir, ec);
  std::printf(
      "crash_harness: runs=%zu dim=%u failed_runs=%zu violations=%zu acked_ops=%zu "
      "checkpoints_acked=%zu kills_during_checkpoint=%zu child_exited_early=%zu -> %s\n",
      c.runs, c.dim, failed_runs, violations, total_acked, total_ckpt, kills_in_ckpt, early_exits,
      violations == 0 ? "PASS" : "FAIL");
  return violations == 0 ? 0 : 1;
}
