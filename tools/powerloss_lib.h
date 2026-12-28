// Power-loss loop core, shared by tests/unit/test_powerloss.cc and tools/powerloss_loop.cc.
// One iteration: random insert/batch/remove/checkpoint/compact workload on a VecDB over
// FaultInjectionEnv, an optional injected Sync/Append failure, SimulatePowerLoss(seed), reopen on
// the real env, check:
//   recovered live set == live set after some prefix p of the attempted data ops, where p is at
//   least the number of ops that were durable (EveryRecord: every acked op; EveryN: up to the last
//   successful Checkpoint) and at most the number of attempted ops. So every durable record is
//   present, nothing never-attempted appears, and removed ids stay removed. Every recovered id
//   must also find itself by its exact vector, and the reopened DB must accept new writes.
#pragma once

#include <stdint.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "core/rng.h"
#include "storage/fault_env.h"
#include "storage/posix_env.h"
#include "vecdb/db.h"

namespace vecdb::powerloss {

constexpr uint32_t kDim = 8;

inline std::vector<float> VecOf(VecId id) {
  std::vector<float> v(kDim);
  for (uint32_t d = 0; d < kDim; ++d) {
    const uint64_t x = splitmix64(static_cast<uint64_t>(id) * 1000003 + d);
    v[d] = static_cast<float>(x >> 40) / static_cast<float>(1 << 24);
  }
  return v;
}

inline Options MakeOptions(const std::string& dir, SyncPolicy sync, Env* env,
                           uint64_t checkpoint_every = 0) {
  Options o;
  o.dir = dir;
  o.dim = kDim;
  o.schema.attrs = {"a", "b"};
  o.hnsw.M = 8;
  o.hnsw.M0 = 16;
  o.hnsw.ef_construction = 32;
  o.sync = sync;
  o.env = env;
  o.checkpoint_every = checkpoint_every;
  return o;
}

// Runs one iteration in `dir` (wiped first). Returns "" on success, else a violation message.
inline std::string RunIteration(uint64_t seed, SyncPolicy sync, const std::string& dir) {
  namespace fs = std::filesystem;
  using Hits = std::vector<std::pair<VecId, float>>;
  uint64_t rs = splitmix64(seed ^ 0x706f7765726c6f73ULL);
  auto rnd = [&rs](uint64_t n) {
    rs = splitmix64(rs);
    return rs % n;
  };
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(fs::path(dir).parent_path(), ec);

  struct Op {
    bool insert;
    VecId id;
  };
  std::vector<Op> ops;  // attempted data ops (the last one may have failed)
  size_t durable = 0;   // ops[0, durable) are guaranteed to survive
  VecId next_id = 0;
  std::vector<VecId> live;
  bool failed = false;
  auto posix = NewPosixEnv();
  FaultInjectionEnv fenv(posix.get());
  const bool keep_prefix = rnd(4) != 0;
  const uint64_t loss_seed = splitmix64(seed);
  const std::string tag = "seed=" + std::to_string(seed) +
                          (sync == SyncPolicy::EveryRecord ? " EveryRecord" : " EveryN") + ": ";
  {
    // One iteration in three also checkpoints by itself, inside an insert or a remove.
    auto r = VecDB::Open(MakeOptions(dir, sync, &fenv, rnd(3) == 0 ? 10 + rnd(20) : 0));
    if (is_error(r)) return tag + "initial Open failed: " + std::get<Status>(r).ToString();
    auto db = std::get<std::unique_ptr<VecDB>>(std::move(r));

    auto do_op = [&](int kind) {  // 0 insert, 1 remove, 2 checkpoint, 3 compact, 4 batch insert
      if (kind == 4) {
        const size_t n = 1 + rnd(12), first = ops.size();
        std::vector<std::vector<float>> vecs;
        for (size_t i = 0; i < n; ++i) vecs.push_back(VecOf(next_id + i));
        std::vector<InsertItem> items;
        for (size_t i = 0; i < n; ++i) {
          items.push_back({next_id + i, vecs[i], {}});
          ops.push_back({true, next_id + i});
        }
        next_id += n;
        if (!db->InsertBatch(items).ok()) {
          failed = true;  // a prefix of the batch may survive: every p in between is allowed
          return;
        }
        for (size_t i = first; i < ops.size(); ++i) live.push_back(ops[i].id);
        if (sync == SyncPolicy::EveryRecord) durable = ops.size();
        return;
      }
      if (kind >= 2) {
        if ((kind == 2 ? db->Checkpoint() : db->Compact()).ok()) {
          durable = ops.size();  // a checkpoint syncs the WAL first
        } else {
          failed = true;
        }
        return;
      }
      Op op{kind == 0, 0};
      if (op.insert) {
        op.id = next_id++;
      } else {
        const size_t k = rnd(live.size());
        op.id = live[k];
      }
      ops.push_back(op);
      Status s;
      if (op.insert) {
        const AttrValue at[] = {{0, static_cast<uint32_t>(op.id % 10)},
                                {1, static_cast<uint32_t>(op.id % 7)}};
        s = db->Insert(op.id, VecOf(op.id), at);
      } else {
        s = db->Remove(op.id);
      }
      if (!s.ok()) {
        failed = true;
        return;
      }
      if (op.insert) {
        live.push_back(op.id);
      } else {
        live.erase(std::find(live.begin(), live.end(), op.id));
      }
      if (sync == SyncPolicy::EveryRecord) durable = ops.size();
    };
    auto pick = [&]() {
      const uint64_t x = rnd(100);
      if (x < 10) return 2;
      if (x < 15) return 3;
      if (x < 22) return 4;
      if (x < 40 && !live.empty()) return 1;
      return 0;
    };

    const uint64_t nops = 3 + rnd(120);
    for (uint64_t i = 0; i < nops && !failed; ++i) do_op(pick());
    if (!failed && rnd(3) == 0) {  // a failing Sync / Append right before the power cut
      if (rnd(2) == 0) {
        fenv.FailSyncAfter(0);
      } else {
        fenv.FailAppendAfter(0);
      }
      static constexpr int kKinds[] = {0, 0, 2, 3, 4};
      do_op(kKinds[rnd(5)]);
    }
    Status s = fenv.SimulatePowerLoss(loss_seed, keep_prefix);
    if (!s.ok()) return tag + "SimulatePowerLoss: " + s.ToString();
  }  // db destroyed after the cut: its handles are stale, the destructor syncs nothing

  auto r = VecDB::Open(MakeOptions(dir, sync, posix.get()));
  if (is_error(r)) return tag + "reopen failed: " + std::get<Status>(r).ToString();
  auto db = std::get<std::unique_ptr<VecDB>>(std::move(r));

  const size_t big = static_cast<size_t>(next_id) + 16;
  auto all = db->Search(VecOf(0), big, True{},
                        Strategy::Pre);  // exact: verification must not be approximate
  if (is_error(all)) return tag + "search failed: " + std::get<Status>(all).ToString();
  std::set<VecId> got;
  for (auto& h : std::get<Hits>(all)) got.insert(h.first);

  // Find a prefix p in [durable, ops.size()] whose live set equals what recovery produced.
  std::set<VecId> model;
  bool ok = false;
  for (size_t p = 0; p <= ops.size(); ++p) {
    if (p > 0) {
      if (ops[p - 1].insert) {
        model.insert(ops[p - 1].id);
      } else {
        model.erase(ops[p - 1].id);
      }
    }
    if (p >= durable && model == got) {
      ok = true;
      break;
    }
  }
  if (!ok) {
    std::string m = tag + "recovered state matches no prefix in [" + std::to_string(durable) +
                    ", " + std::to_string(ops.size()) + "] of attempted ops; recovered " +
                    std::to_string(got.size()) + " ids";
    std::set<VecId> dm;  // durable-prefix model, for the message
    for (size_t p = 0; p < durable; ++p) {
      if (ops[p].insert) {
        dm.insert(ops[p].id);
      } else {
        dm.erase(ops[p].id);
      }
    }
    for (VecId id : dm) {
      if (!got.count(id)) {
        m += "; durable id " + std::to_string(id) + " missing";
        break;
      }
    }
    for (VecId id : got) {
      if (id >= next_id) {
        m += "; never-attempted id " + std::to_string(id) + " present";
        break;
      }
    }
    return m;
  }
  for (VecId id : got) {
    auto h = db->Search(VecOf(id), 1, True{}, Strategy::Pre);
    if (is_error(h) || std::get<Hits>(h).empty() || std::get<Hits>(h)[0].first != id) {
      return tag + "id " + std::to_string(id) + " does not find itself by its vector";
    }
  }
  const VecId fresh = next_id + 1000;
  const AttrValue at[] = {{0, 1}, {1, 2}};
  if (Status s = db->Insert(fresh, VecOf(fresh), at); !s.ok()) {
    return tag + "insert after recovery failed: " + s.ToString();
  }
  if (Status s = db->Checkpoint(); !s.ok()) {
    return tag + "checkpoint after recovery failed: " + s.ToString();
  }
  return "";
}

}  // namespace vecdb::powerloss
