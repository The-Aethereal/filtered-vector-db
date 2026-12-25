# Cluster (Prajna, IIT Bombay) — facts and rules

Checked on 2026-12-26 with short probe jobs. SLURM cluster with a login node (`login1`) and GPU nodes.

## Rules for everyone, agents included
1. Agents may ssh and submit jobs with the human's login. The human types the authenticator code and the password.
2. Nothing heavy on the login node: only git, editing, downloads, `pip install` and `sbatch`.
3. Heavy work goes through `sbatch`. `srun` is refused outside the `interactive` partition. Always give `--mem`
   (there is no default limit) and a time limit, and ask for no GPU unless the job uses one.
4. Durability tests and builds run on the node's local disk (`/tmp`, `mktemp -d`, removed by a `trap`), never on Lustre.
5. No sudo, no system packages. Work only in your own folder; never touch other users' files or jobs.
6. If a quota refuses a job, use another partition you are entitled to or wait. Don't work around it.
7. Never commit keys, passwords, tokens, usernames or internal addresses.

## Access
- Off campus, the IITB VPN must be up first (OpenVPN Connect 3 with the IITB profile). It asks for a new login after 8 hours.
- Every ssh login needs an authenticator code and a password. OpenSSH on Linux/WSL can reuse one login
  (`ControlMaster auto`, `ControlPersist`); Windows OpenSSH cannot.
- Batch jobs survive a dropped VPN or ssh connection. There is no tmux on the login node.

## Facts
| Item | Value |
|---|---|
| Login node | `login1`, Rocky Linux 8.10, 32 virtual cores, 94 GB RAM, shared; internet over https (ftp blocked) |
| Scheduler | SLURM (`/opt/slurm/bin`); pass the QOS with the partition, e.g. `-p a40 --qos=a40` |
| `a40` | 19 nodes, 64 logical CPUs, 503 GB RAM, 4× A40; max 4 days |
| `l40` (default) | 6 nodes, 32–64 logical CPUs, 440–503 GB RAM, 8× L40; max 2 days |
| `dgx`, `dgx-mpi` | 9 nodes, 256 logical CPUs, 2 TB RAM, 8 GPUs (6 of the 9 nodes were down); max 6 days |
| `interactive`, `debug` | max 4 h / 30 min; `debug` refused us with a group submit limit |
| CPU of the `a40` nodes | 2× AMD EPYC 7313 (16 cores each, 2 threads, 2 NUMA nodes); AVX2 + FMA, no AVX-512 |
| Compute-node internet | none: fetch dependencies on the login node |
| Compilers | system GCC 8.5 (too old); GCC 15.1.0 from Spack in `/lustre-flash/apps/spack` |
| CMake, Ninja | not installed: `pip install cmake ninja` in a venv |
| Python | 3.11.5 (Anaconda), first in `PATH` |
| Node-local disk | `/tmp`, xfs, 889 GB |
| Home | Lustre, shared |
| `perf_event_paranoid` | 2 (user-space counters only) |

## Running Gate 3 there
[`scripts/slurm/gate3_prajna.sbatch`](../scripts/slurm/gate3_prajna.sbatch); its header lists the one-time setup.

## Laptop facts (from scripts/env_report.sh, until the cluster works)
| Item | A's laptop | B's laptop |
|---|---|---|
| OS (WSL2? distro) | | WSL2 Ubuntu 24.04 |
| CPU model, physical cores | | i9-13900H, 10 cores / 20 threads (hybrid P+E) |
| SIMD flags | | avx2 fma (no avx512) |
| RAM | | 7.6 GiB in WSL |
| gcc / clang / cmake | | 13.3 / 18.1 / 3.28 |
