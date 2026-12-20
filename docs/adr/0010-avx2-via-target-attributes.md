# 0010 — AVX2 kernels via target attributes, not a global -mavx2

Date: 2026-12-20 · Status: accepted (kernels not yet implemented)

**Decision.** AVX2 distance kernels are compiled with per-function target attributes
(`__attribute__((target("avx2,fma")))`) and chosen at runtime by `detect_simd()`. The project is not built
with `-mavx2` or `-march=native`. This replaces the "own target with `-mavx2 -mfma`" note in ARCHITECTURE.md.

**Why.** A global flag lets the compiler emit AVX2 anywhere and the binary crashes on CPUs without it. Target
attributes confine AVX2 to the kernels and need no extra CMake target.

**Consequence.** The scalar path stays the portable reference and the test oracle. Non-x86 builds
(NEON on the Mac) need `#if` guards around the attributes.
