# Release checklist (v1.0)

Owner: the human (pushes, tags, and submits). Agents prepare files only.
Deadline: VectorForge submission by **20 Jan 2027**.

## 1. Code freeze

- [ ] Announce the freeze in the team channel. From this point, only fixes that have a test.
- [ ] Confirm `main` has no open PRs and no uncommitted work in either worktree (`git status` clean).
- [ ] Run `./scripts/check.sh asan` once on the frozen commit.
- [ ] Record the frozen commit hash here: `________`

## 2. Version and tag

- [ ] `include/vecdb/version.h` declares `version()`. Its implementation in `src/core/version.cc`
      returns `"0.1.0"`. Decide the v1.0 string. Changing it touches a public header, so it needs
      the other person's approval (AGENTS.md, section 3).
- [ ] Move the `[Unreleased]` entries in `CHANGELOG.md` under a `## [1.0.0] - YYYY-MM-DD` heading.
- [ ] Tag: `git tag -a v1.0.0 -m "vecdb v1.0.0"` then `git push origin v1.0.0` (human only).

## 3. CI

- [ ] GitHub Actions (`.github/workflows/ci.yml`) is green on the tagged commit.
- [ ] Release preset (`release`) and asan preset both pass locally or in CI.

## 4. Reproduce

- [ ] Run the reproducibility script on a clean clone. The script (`REPRODUCE.md` / `reproduce.sh`)
      is not on the current branch, so confirm it has been merged before this step.
- [ ] Save the output to `results/` and check that the numbers match the README.

## 5. README

- [ ] Fill in the measured numbers: recall@10, QPS, build time, peak RSS, and the durability demo
      result. Each number must point to a file in `results/`.
- [ ] Add the demo video link (public, opens without a permission request).
- [ ] Add build and run instructions and a link to `CHANGELOG.md`.
- [ ] Check that `LICENSE` exists. It does not exist in this repository as of Day 20. **Do not add one
      without the team's decision.** Ask the human which license to use.

## 6. Demo video

- [ ] Record up to 10 minutes: architecture, then durability demo (`kill -9` and recover), then
      the filtered-search chart, then the paper-search application.
- [ ] Upload it so it opens without a sign-in or permission request.
- [ ] Link it from the README.

## 7. VectorForge submission

- [ ] Make the GitHub repository public.
- [ ] Submit the public repository link to VectorForge before **20 Jan 2027**.
- [ ] Save the submission confirmation to `docs/status/` or the team channel.

## 8. After release

- [ ] Write the retrospective from `docs/RETRO_TEMPLATE.md`.
- [ ] Open the next development branch from the tag.
