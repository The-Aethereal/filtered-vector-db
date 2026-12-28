#!/usr/bin/env python3
"""Breaks one important line at a time and checks that the test suite notices.

  python3 scripts/mutation_check.py [--build build/mutants] [--jobs 8] [--only planner]

Works on a copy of the repository in --build, never on the checkout. Every mutant must make at least one test fail; one that
survives means that the tests do not guard that line."""
import argparse
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# (what it breaks, file, text that occurs once, replacement)
MUTANTS = [
    ("apply before the log is synced: no fsync per record", "src/storage/wal_writer.cc", "policy_ == SyncPolicy::EveryRecord ||", "false ||"),
    ("a failed fsync does not poison the log", "src/storage/wal_writer.cc", 'poison_ = Status::IOError("WAL writer poisoned by sync failure: " + s.ToString());', ""),
    ("a snapshot is renamed before it is synced", "src/storage/snapshot.cc", "if (s.ok()) s = f->Sync();", ""),
    ("the rename of a snapshot is not made durable", "src/storage/snapshot.cc", "if (s.ok()) s = env->SyncDir(dir);", ""),
    ("section checksums are ignored", "src/storage/snapshot.cc", "if (crc32c(dst) != e->crc)", "if (false)"),
    ("retention deletes one log segment too many", "src/db/db.cc", "if (segs[i + 1].first <= older_lsn + 1)", "if (segs[i].first <= older_lsn + 1)"),
    ("compaction swaps before its snapshot is safe", "src/db/db.cc", "if (Status s = WriteSnapshot(fresh); !s.ok()) return s;\n", "std::swap(st, fresh);\n  if (Status s = WriteSnapshot(st); !s.ok()) return s;\n  std::swap(st, fresh);\n"),
    ("checkpoint holds the state lock", "src/db/db.cc", "if (Status s = WriteSnapshot(st); !s.ok()) return s;", "auto xl = WriteLock();\n  if (Status s = WriteSnapshot(st); !s.ok()) return s;"),
    ("a batch syncs before its last record", "src/db/db.cc", "/*more=*/i + 1 < items.size()", "/*more=*/true"),
    ("a deleted vector stays in the filters", "src/db/db.cc", "live.remove(it->second);", ""),
    ("a torn tail is not cut", "src/storage/wal_reader.cc", "s = env->Truncate(path, r.valid_bytes());", ""),
    ("a cut tail is not synced", "src/storage/wal_reader.cc", "if (s.ok()) s = f->Sync();", ""),
    ("a gap in the log is accepted", "src/storage/wal_reader.cc", "} else if (r.first_lsn() != next) {", "} else if (false) {"),
    ("a damaged settings file is accepted", "src/db/settings.cc", "if (tail.u32() != crc32c(all))", "if (false)"),
    ("the stored M is ignored on reopen", "src/db/db.cc", "impl->cfg = std::get<Settings>(std::move(stored));", "impl->cfg = std::get<Settings>(std::move(stored));\n    impl->cfg.hnsw = opts.hnsw;"),
    ("neighbours are the closest ones, not spread out", "src/index/hnsw.cc", "        good = false;\n", "        good = true;\n"),
    ("a traversal returns failing nodes", "src/index/hnsw.h", "        if (ok) {\n          best.push(x);", "        if (ok || !ok) {\n          best.push(x);"),
    ("strict traversal measures failing nodes", "src/index/hnsw.h", "if (strict && !ok) continue;", "if (strict && !ok && false) continue;"),
    ("a permissive search ignores its budget", "src/index/hnsw.h", "if (st->dist_comps >= max_dist_comps) {", "if (st->dist_comps >= max_dist_comps && false) {"),
    ("no fallback when a strategy finds too few", "src/query/strategies.cc", "if (out.size() < want) {", "if (false) {"),
    ("the planner uses strict without local density", "src/query/planner.cc", "local_s >= cfg_.strict_min_ratio * p.s", "true"),
    ("the planner ignores what is around the query", "src/query/strategies.cc", "if (lp.checked > 0) local_s = lp.local_s;", ""),
    ("rows without the attribute match a range from 0", "src/meta/filter_eval.cc", "std::max(q.lo, 1u)", "q.lo"),
    ("deleting forgets one attribute", "src/meta/metadata_store.cc", "for (size_t a = 0; a < inverted_.size(); ++a) {\n    if (id >=", "for (size_t a = 1; a < inverted_.size(); ++a) {\n    if (id >="),
    ("a NaN vector is accepted", "src/db/db.cc", "return std::isfinite(s);", "return true;"),
]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", default="build/mutants")
    ap.add_argument("--jobs", type=int, default=8)
    ap.add_argument("--only", default="", help="only the mutants with this text in their description")
    ap.add_argument("cmake", nargs="*", help="extra arguments for cmake, after --")
    a = ap.parse_args()
    copy = os.path.abspath(os.path.join(ROOT, a.build, "source"))
    shutil.rmtree(copy, ignore_errors=True)
    # New file times: after an interrupted run the build must not reuse an object made from a broken source.
    shutil.copytree(ROOT, copy, copy_function=shutil.copy, ignore=shutil.ignore_patterns("build*", ".git", "web", "data", "results", "docs", "snaps"))
    build = os.path.join(os.path.dirname(copy), "out")

    def sh(*cmd):
        return subprocess.run(cmd, capture_output=True, text=True)

    def suite():
        b = sh("cmake", "--build", build, "-j", str(a.jobs), "--target", "vecdb_tests", "vecdb", "paper_search", "vecdb_c")
        if b.returncode:
            return "does not compile: " + "".join(re.findall(r"error: .*\n", b.stdout))[:200]
        t = sh("ctest", "--test-dir", build, "-j", str(a.jobs), "--timeout", "60", "--stop-on-failure")
        return re.findall(r"^\s*\d+ - (\S+) \((?:Failed|Timeout|SEGFAULT|Subprocess aborted)\)", t.stdout, re.M)

    c = sh("cmake", "-S", copy, "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Debug", "-DVECDB_BUILD_BENCH=OFF", *a.cmake)
    if c.returncode:
        sys.exit(c.stderr)
    clean = suite()
    if clean:
        sys.exit("the unchanged suite fails: %s" % clean)
    survived = 0
    for what, path, old, new in MUTANTS:
        if a.only not in what:
            continue
        file = os.path.join(copy, path)
        with open(file, encoding="utf-8") as f:
            good = f.read()
        if good.count(old) != 1:
            sys.exit("%s: found %d times in %s: %r" % (what, good.count(old), path, old))
        with open(file, "w", encoding="utf-8") as f:
            f.write(good.replace(old, new))
        failed = suite()
        with open(file, "w", encoding="utf-8") as f:
            f.write(good)
        ok = isinstance(failed, list) and failed
        survived += not ok
        print("%-8s %-52s %s" % ("caught" if ok else "SURVIVED", what,
                                 "by " + failed[0] if ok else failed or ""), flush=True)
    print("%d survived" % survived)
    sys.exit(survived > 0)


if __name__ == "__main__":
    main()
