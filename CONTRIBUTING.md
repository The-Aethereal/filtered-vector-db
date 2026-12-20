# CONTRIBUTING — house rules (DRAFT from the roadmap, Day 1 ↔; A and B: confirm or edit in the first PR review)

## Errors
- Functions that can fail return `Status` or `Result<T>` (`std::variant<T, Status>`); callers must check.
  No exceptions for expected errors (bad file, corruption, not found). Codes: `OK, NotFound, AlreadyExists, Corruption, IOError, InvalidArgument`.
- Inserting a VecId that is already live → `AlreadyExists` (no silent overwrite). A deleted id may be re-inserted and gets a new NodeId.
- Removing an unknown or already-deleted VecId → `NotFound`, checked **before** anything is logged.
- C++20, but no `std::format` / `std::expected` (GCC 11 lacks them).

## Naming and style
- `clang-format` (Google base, 100 columns) is the style; run `clang-format -i` on changed files.
- Files `snake_case.cc/.h`; types `PascalCase`; functions and variables `snake_case`; members end with `_`; constants `kPascalCase`.
- Namespace `vecdb` (sub-namespaces per module, e.g. `vecdb::io`). Public API only in `include/vecdb/`.
- Binary formats: write field by field, little-endian; never `memcpy` a struct to disk.

## Branches, PRs, review
- `main` is protected: changes go through PRs; CI must be green.
- Branch names: `a/<topic>` or `b/<topic>`. Commits: `dayNN-<A|B>: <what>`.
- PRs under ~400 lines. A PR that changes a shared header (`include/vecdb/` or any module interface) needs the other person's approval before merge.
  Any other PR may merge once CI is green and is reviewed in the other person's next session.
- Every roadmap "Done when" becomes a test or a committed script.

## Build
`./scripts/check.sh [debug|asan|tsan|release]` — configure, build and test. Presets live in `CMakePresets.json`.
