# 0001 — Local-first development while the cluster is unreachable

Date: 2026-12-20 · Status: accepted

**Decision.** Build, test and run small experiments on the laptops (WSL2 Ubuntu / Linux) and GitHub Actions.
Python data scripts fall back to CPU when no GPU is present. Cluster-only work (env report, partition, queue
time, GPU jobs, final benchmarks) is parked in docs/PLAN.md and done by whoever has access.

**Why.** B can't reach the cluster from home; nothing before Day 15 truly needs it.

**Consequence.** Final benchmarks (Days 15–17) still need a quiet cluster node; access must work before Day 13.
Coding agents never touch the cluster.
