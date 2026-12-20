#!/usr/bin/env bash
# env_report.sh - print a markdown environment report to stdout.
#
# Usage:  ./scripts/env_report.sh > docs/env/<name>.md
#
# Every section tolerates missing tools: they print "n/a" instead of failing.
set -uo pipefail

have() { command -v "$1" >/dev/null 2>&1; }

# Print a markdown section heading.
sec() { printf '\n## %s\n\n' "$1"; }

# First line of "<tool> --version", or n/a if the tool is missing.
ver() {
  if have "$1"; then "$1" --version 2>&1 | head -n 1; else echo "n/a"; fi
}

# Value of one "Label: value" line from lscpu, or n/a.
lscpu_val() {
  local v=""
  have lscpu && v=$(lscpu | awk -F': *' -v k="$1" '$1 == k {print $2; exit}')
  echo "${v:-n/a}"
}

echo "# Environment report"

sec "Host"
distro=$(awk -F= '/^PRETTY_NAME=/ {gsub(/"/, "", $2); print $2}' /etc/os-release 2>/dev/null)
if grep -qi microsoft /proc/version 2>/dev/null; then wsl=yes; else wsl=no; fi
echo "- hostname: $(hostname 2>/dev/null || echo n/a)"
echo "- kernel: $(uname -srm 2>/dev/null || echo n/a)"
echo "- distro: ${distro:-n/a}"
echo "- running under WSL: $wsl"

sec "CPU"
flags=$(grep -m1 '^flags' /proc/cpuinfo 2>/dev/null | tr ' ' '\n')
simd=$(printf '%s\n' "$flags" | grep -xE 'avx2|fma|avx512f|sse4_2' | sort -u | tr '\n' ' ')
echo "- model: $(lscpu_val 'Model name')"
echo "- sockets: $(lscpu_val 'Socket(s)')"
echo "- physical cores per socket: $(lscpu_val 'Core(s) per socket')"
echo "- threads per core: $(lscpu_val 'Thread(s) per core')"
echo "- logical CPUs (threads): $(lscpu_val 'CPU(s)')"
echo "- NUMA nodes: $(lscpu_val 'NUMA node(s)')"
echo "- SIMD flags: ${simd:-n/a}"

sec "Memory"
ram=$(free -h 2>/dev/null | awk '/^Mem:/ {print $2}')
echo "- RAM total: ${ram:-n/a}"

sec "Tools"
for t in gcc g++ clang cmake ninja python3 git valgrind perf; do
  echo "- $t: $(ver "$t")"
done
echo "- /proc/sys/kernel/perf_event_paranoid: $(cat /proc/sys/kernel/perf_event_paranoid 2>/dev/null || echo n/a)"

sec "Disks"
echo '```'
df -hT /tmp "$HOME" . 2>/dev/null || echo n/a
echo '```'

sec "GPU"
gpu=""
if have nvidia-smi; then
  gpu=$(nvidia-smi --query-gpu=name,memory.total --format=csv,noheader 2>/dev/null || true)
fi
echo "- ${gpu:-none}"

sec "Network"
if curl -sI --max-time 5 https://github.com >/dev/null 2>&1; then net=yes; else net=no; fi
echo "- internet (https://github.com reachable): $net"

sec "SLURM"
if have sinfo; then
  echo '```'
  sinfo -o '%P %c %m %f %G' 2>/dev/null || echo n/a
  echo '```'
else
  echo "not a SLURM cluster"
fi
