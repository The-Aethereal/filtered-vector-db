# Copy-paste prompts for the coding agent (OpenCode / Cline / Kilo)

Start a **new session** for each prompt. Fill the <...>.

## Start a roadmap task
I am person <A|B>. Read AGENTS.md's reading protocol and docs/status/<A|B>.md.
Today's task: Day <NN>, "<task line from the day file>".
First tell me your plan in ≤5 lines and the files you'll touch. Then implement it, run ./scripts/check.sh until green,
update docs/status/<A|B>.md and commit as described in AGENTS.md §4.

## Small bug fix (cheap)
I am person <A|B>. Don't read the roadmap. Bug: <symptom / failing test / error line>.
Likely in <file>. Fix it with the smallest change, add a regression test, run ./scripts/check.sh, update the status Log line and commit.

## Apply the Opus review
I am person <A|B>. Apply these review fixes exactly, nothing else:
<paste the BUG items / prompt Opus gave>
Run ./scripts/check.sh (and ./scripts/check.sh asan), update status, commit "dayNN-<X>: review fixes".

## Make a handoff (when stuck)
Stop changing code. Fill docs/agent/handoff-template.md into ./handoff.md from this session (exact errors, what you tried,
files and lines). Then run ./scripts/pack_for_opus.sh -n handoff.md <the 2–4 most relevant source files>.
