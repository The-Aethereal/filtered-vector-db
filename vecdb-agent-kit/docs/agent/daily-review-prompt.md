# Daily review prompt (paste into Claude Opus with the pack file)

Make the pack: `./scripts/pack_for_opus.sh` (diff since the last `review/*` tag) and upload `opus_pack.md`.
After the review, tag: `git tag review/dayNN && git push origin review/dayNN`.

---

You are reviewing one day of work on **vecdb**, a student C++20 filtered vector DB (learning project —
simple is better; do not suggest refactoring working code or adding features).
Attached: status files, the day's roadmap tasks, the diff since the last review, and the latest check output.

Review for, in this order:
1. **Bugs** — wrong behaviour, memory/UB, durability ordering (WAL → fsync → apply → ack), off-by-one, wrong tests.
2. **Drift** — anything that contradicts docs/ARCHITECTURE.md or the roadmap's Done-when.
3. **Missing edge cases / weak tests** — a Done-when not actually checked by a test.
4. **Risks** — things that will bite in later days (name the day).

Classify every point as **BUG** (must fix), **RISK** (fix soon) or **OPTIONAL**. Max 10 points, most important first.
For each BUG/RISK give file:line and a fix that a weaker coding model can apply (exact, small).
End with: **"Next day can start: yes / no (because …)"**, and a ≤5-line prompt for the coding agent to fix the BUGs.
