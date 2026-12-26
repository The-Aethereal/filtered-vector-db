# SETUP — for the humans (agents don't need to read this)

## 0. Put this kit in the repo (once, by whoever creates the repo)
1. Create an empty GitHub repo `vecdb` (both of you as collaborators). Protect `main` later on Day 1.
2. Clone it inside WSL (step 1), copy everything from this kit into it, then:
   `git add -A && git commit -m "day00: agent kit" && git push`.

## 1. Windows laptop → WSL2 Ubuntu (your real dev machine)
In PowerShell (admin): `wsl --install -d Ubuntu-24.04`, reboot, create a Linux user.
Inside Ubuntu:
```bash
sudo apt update && sudo apt install -y build-essential g++ clang clang-format cmake ninja-build git gdb valgrind python3-venv curl unzip
cmake --version              # need ≥ 3.24 (24.04 ships 3.28)
lscpu | grep -o 'avx2\|fma\|avx512f' | sort -u   # your laptop's SIMD flags
```
- **Keep the repo inside `~` (e.g. `~/vecdb`), never under `/mnt/c/...`** — it's much faster there, and fsync/rename behave like real Linux (the durability tests depend on that).
- Editor: VS Code on Windows + the "WSL" extension → `code ~/vecdb` from the Ubuntu terminal.
- Git identity + GitHub: `git config --global user.name ...`, `user.email ...`; `ssh-keygen -t ed25519`, add `~/.ssh/id_ed25519.pub` to GitHub.
- Python: `curl -LsSf https://astral.sh/uv/install.sh | sh` (uv), then per project `uv venv && uv pip install numpy torch` (CPU torch is fine).

## 2. OpenCode (primary agent) inside WSL
```bash
curl -fsSL https://opencode.ai/install | bash
cd ~/vecdb && opencode
```
- In OpenCode: `/connect` → OpenCode Zen, then `/models` to pick a free model.
- It auto-loads `AGENTS.md`; `opencode.json` in the repo sets the permissions (push / ssh / sbatch denied, rm asks).
  The file uses the V2 `permissions` array. If your OpenCode version complains about it, update OpenCode.
- Backup agent: Cline or Kilo Code in VS Code. Cline reads `.clinerules` (which points to AGENTS.md); Kilo Code reads AGENTS.md.

## 3. Daily workflow (both of you)
1. `git pull` (merge your partner's work) → open `docs/status/<you>.md`.
2. Split the day's tasks (`docs/roadmap/day-NN.md`) into 4–5 micro-tasks.
3. Per micro-task: **new agent session** → paste a prompt from `docs/agent/session-prompts.md` →
   agent implements, runs `./scripts/check.sh`, updates status, commits → you skim the diff → `git push`.
4. Stuck? Agent writes `handoff.md` → `./scripts/pack_for_opus.sh -n handoff.md <2–4 files>` → upload `opus_pack.md` to Claude.
5. End of day: `./scripts/pack_for_opus.sh` → upload with `docs/agent/daily-review-prompt.md` → apply BUG fixes
   (new agent session) → `git tag review/dayNN && git push --tags`.

Why it saves tokens: the agent reads AGENTS.md + one ~60-line status file + one ~2k-token day file, not the 91-page PDF;
a small bug fix reads only the status file and the files involved; Opus sees one pack (diff + status), not your chat history.

**Learning note.** The roadmap says learning comes first, and VectorForge evaluators may ask you to explain or modify
your code. Decide per day which parts *you* write (e.g. HNSW search/insert, WAL reader) and let agents do boilerplate
(CMake, CI, scripts, tests). Read every agent diff before pushing.

## 4. Two people, one repo
- Each of you only edits your own `docs/status/<A|B>.md` → no merge conflicts on status.
- Work on short branches (`b/day01-fvecs`) → PR → merge on green CI (shared headers need the other's approval; see CONTRIBUTING.md).
- Shared decisions → `docs/adr/NNNN-*.md`.

## 5. Cluster — later (when reachable)
Agents never touch the cluster; code travels by git (see docs/cluster.md):
```bash
# laptop ~/.ssh/config  (fill real names; add ProxyJump if the institute needs a gateway/VPN from outside)
Host iitb
    HostName <login-node-hostname>
    User <your-username>
    IdentityFile ~/.ssh/id_ed25519
```
`ssh-copy-id iitb` once (password asked one time), then `ssh iitb` → `tmux` → `git clone`/`git pull` → `cmake --preset release` on the login node → `sbatch ...`.
Off campus: ask the HPC admins whether there's a VPN or gateway host — that's usually why it fails from home.
(Optional later: VS Code Remote-SSH to the login node for editing there. Running an agent on the login node is possible but not needed.)
