# 0004 — CRoaring via FetchContent instead of a vendored amalgamation

Date: 2026-12-20 · Status: accepted (A to confirm in review)

**Decision.** CRoaring v5.7.1 is fetched with FetchContent (like GoogleTest v1.17.0 and Google Benchmark v1.9.4),
built as its own static library, and its headers are SYSTEM so they can't trip our `-Werror`.
Include it as `#include "roaring/roaring.hh"`; link `roaring::roaring` (vecdb_core already does, PUBLIC).

**Why.** The roadmap vendored the 3-file amalgamation only because cluster compute nodes may be offline.
We have no cluster access now (ADR 0001), and FetchContent keeps all three dependencies the same way.

**Consequence.** The first configure needs internet; later rebuilds work offline with
`-DFETCHCONTENT_FULLY_DISCONNECTED=ON`. If a cluster compute node is offline, configure on the login node first.
