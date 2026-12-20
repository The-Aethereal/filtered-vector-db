# Cluster (IITB HPC) — facts and rules

Status: **not reachable by A or B yet** (off campus). Until then, laptop facts go in the second table. Fill the facts below on Day 1 (cluster version).

## Rules for everyone, agents included
1. Agents never ssh, sbatch or srun. The human runs cluster commands.
2. Never run heavy work on the login node: it's for git, editing, configuring CMake (needs internet), downloads and `sbatch`.
3. Heavy CPU/GPU work goes through SLURM (`srun --pty` for short interactive, `sbatch` for long). Respect allocation limits.
4. Durability tests run on node-local disk (`/tmp`, `$TMPDIR`), never on NFS/Lustre home directories.
5. No sudo, no system packages; use `module load`, `pip --user` / `uv`, or build in your home.
6. Never commit or paste keys, passwords, hostnames-with-credentials or tokens.

## How code gets to the cluster
Laptop → `git push` (human) → on the login node: `git pull` → `cmake --preset release` (login node, has internet) →
`sbatch scripts/slurm/<job>.sbatch` → results JSON committed from the cluster.

## Facts (fill from scripts/env_report.sh on a compute node)
| Item | Value |
|---|---|
| Login host / jump host / VPN needed? | |
| Linux distro / version | |
| CPU partition for benchmarks (asked admins?) | |
| CPU model, cores/node, sockets (NUMA) | |
| SIMD flags (avx2, fma, avx512f) | |
| GPU partition / model / CUDA | |
| gcc / clang / cmake versions (module names) | |
| perf allowed? (perf_event_paranoid) | |
| Node-local disk path and type | |
| Compute-node internet? | |
| Scratch path + quota | |
| `--exclusive` test job queue time | |

## Laptop facts (from scripts/env_report.sh, until the cluster works)
| Item | A's laptop | B's laptop |
|---|---|---|
| OS (WSL2? distro) | | WSL2 Ubuntu 24.04 |
| CPU model, physical cores | | i9-13900H, 10 cores / 20 threads (hybrid P+E) |
| SIMD flags | | avx2 fma (no avx512) |
| RAM | | 7.6 GiB in WSL |
| gcc / clang / cmake | | 13.3 / 18.1 / 3.28 |
