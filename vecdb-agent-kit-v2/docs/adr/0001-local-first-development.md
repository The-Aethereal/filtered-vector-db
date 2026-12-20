# 0001 — Local-first development while the cluster is unreachable

Date: 2026-12-20 · Status: accepted

**Decision.** Build, test and run small experiments on the laptops (WSL2 Ubuntu / Linux) and GitHub Actions.
Python data scripts fall back to CPU when no GPU is present. Cluster-only work (env report, partition, queue
time, GPU jobs, final benchmarks) is parked in docs/PLAN.md and done by whoever has access.

**Why.** Neither A nor B can reach the cluster from off campus; nothing before Day 15 truly needs it.

**Consequence.** Final benchmarks prefer a quiet cluster node; if there's no access by Day 13, they run on the quieter laptop with the substitutes in docs/PLAN.md, and the README states the hardware.
Coding agents never touch the cluster.
