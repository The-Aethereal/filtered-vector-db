# AGENTS.md — read this first (it is the index)

Project: **vecdb**, a filtered vector database in C++20 (HNSW + Roaring-bitmap filters + WAL/snapshots),
built by two students in 20 days as a *learning* project and a team entry for ACM IITR VectorForge
(deadline 20 Jan 2027). **Keep it simple. Do not over-engineer. Do the task asked, nothing more.**

People: **A** = index & query (HNSW, filters, planner, SIMD). **B** = storage, cluster & data
(WAL, snapshots, crash tests, metadata, CLI, scripts). The human tells you whose task this is.

## 1. Reading protocol (progressive — save tokens)

Read **only** what the task needs, in this order, and stop as soon as you have enough:

| Step | Read | When |
|---|---|---|
| 1 | this file | always (auto-loaded) |
| 2 | `docs/status/<A or B>.md` | always, at session start — it says the current day and task |
| 3 | `docs/roadmap/day-NN.md`, only your person's section (A/B/↔) | when starting a roadmap task |
| 4 | `docs/roadmap/howto/<topic>.md` | when implementing that component (pitfalls live there) |
| 5 | `docs/ARCHITECTURE.md` — **grep** for the one interface you need, don't read it all | when touching a module interface or file format |
| 6 | source files you will change, plus the headers they include | always, but only those |

Rules:
- **Small bug fix / follow-up task:** steps 1, 2 and 6 only.
- Never read: the roadmap PDF, `third_party/`, `build*/`, `data/`, `results/*.json` (unless asked), the other person's status file (unless your task touches their module).
- Use `grep -rn`, `ls`, `git log --oneline -10`, `git diff` instead of opening whole files or folders.
- Within one session, don't re-read a file you already read unless it changed.

Other files you may need: `docs/PLAN.md` (20-day overview, cut list, no-cluster changes),
`docs/cluster.md` (cluster facts and rules), `docs/roadmap/risks-and-cuts.md`,
`docs/roadmap/final-outputs.md`, `docs/adr/` (decisions), `CONTRIBUTING.md` (code conventions, written Day 1).

## 2. Verification loop (mandatory)

After **every** code edit, run:

```bash
./scripts/check.sh          # configure + build + all tests (debug preset); prints only errors
./scripts/check.sh asan     # also run before you finish any task that touches memory/pointers
```

(`check.sh` needs configure, build **and** test presets named `debug`, `asan`, `tsan`, `release` in
`CMakePresets.json` — Day 1 A creates them; until then it just says "nothing to build".)
Fix every error and failing test before you say you're done. Never disable, skip or weaken a test
or a warning flag to make it pass. If you can't fix it in 3 honest attempts, stop and write a
handoff (section 5).

## 3. Permissions

| Action | Allowed? |
|---|---|
| Read repo, grep, git status/diff/log | yes |
| Edit files inside the task's scope; write tests | yes |
| Run `scripts/check.sh`, cmake, ctest, small local programs | yes |
| `git add` + `git commit` at the end of a task | yes |
| Add a dependency (CMake, pip); small interface or file-layout changes | yes (the agent acts as A and B since 2026-12-25) |
| Change an on-disk format (WAL, snapshot) | yes, with an ADR, a version bump, and old files still readable |
| Refactor code outside the task, rename things "for cleanliness" | **no** |
| Delete files, `git reset --hard`, rewrite history | **explicit approval** |
| `git push` to `main`, tags | yes, after `check.sh debug` + `asan` + a Clang build; GitHub CI must be green |
| ssh / SLURM on the IITB machine | yes, within `docs/cluster.md` (own scratch space only, never other users' files or jobs) |
| Heavy jobs (> ~2 min, 1M-vector builds, big sweeps) | yes, on the cluster if there is one; poll, no fixed sleeps |
| Secrets (keys, passwords, tokens) in code, logs, commits or docs | **never** |

## 4. Session protocol (micro-sessions)

One session = one small task (~30–60 min of work, a PR under ~400 lines). The human starts a
**fresh** agent session for each task so context stays small.

**Start:** `git status` (must be clean; if not, tell the human) → read `docs/status/<X>.md` →
state in 2–3 lines what you will do and which files you'll touch → wait for "go" if the task is unclear.

**End:**
1. `./scripts/check.sh` is green.
2. Update `docs/status/<X>.md`: rewrite **Now / Next / Blockers**, tick the day's task, and add
   **one** line at the top of **Log** (`YYYY-MM-DD dayNN: what was done — commit <short-hash>`).
   Keep only the newest 8 log lines; delete older ones. Never let the file grow past ~60 lines.
3. If the project direction changed (a cut, a new decision, an interface change), write a short
   `docs/adr/NNNN-title.md` (5–10 lines: decision, why, consequence) and mention it in the log line.
4. Commit: `git add -A && git commit -m "dayNN-<A|B>: <what>"`, then push when the checks in section 3 pass.

## 5. When stuck

Stop after 3 failed attempts at the same error (or if you are going in circles). Do **not** keep
trying random changes. Write `handoff.md` in the repo root (gitignored) using
`docs/agent/handoff-template.md`, then tell the human: "Stuck — see handoff.md".

## 6. Code rules (short)

- C++20, but **no** `std::format` / `std::expected` (GCC 11). Errors via the project's `Status` / `Result<T>`; no exceptions for expected errors.
- Binary formats: serialize field by field, little-endian. Never `memcpy` a struct to disk.
- `-Wall -Wextra -Wpedantic -Werror` on project code. Don't add `#pragma` to silence warnings.
- Every "Done when" in the roadmap becomes a test or a committed script.
- Don't invent APIs: if a library call or header is uncertain, check the header in the repo
  (e.g. `grep -n fastunion third_party/roaring/roaring.hh`) instead of guessing.
- Don't use FAISS, hnswlib, Annoy etc. in the engine (VectorForge rule). hnswlib only in `scripts/hnswlib_ref.py`.

## 7. Environment

Development happens on each person's machine (Linux / WSL2 Ubuntu) and in GitHub Actions CI.
The IITB machine is used for heavy runs. Facts and rules: `docs/cluster.md`.
Durability tests must run on a local Linux filesystem (WSL: inside `~`, never under `/mnt/c`).
