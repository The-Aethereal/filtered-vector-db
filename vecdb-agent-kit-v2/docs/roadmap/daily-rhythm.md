# Daily rhythm & how to read a day

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

Five phases, each ending with a gate you can test. A = index & query, B = storage, cluster
& data, ↔ = integration point where both must meet. Every “Done when” should become a
test or a script committed to the repo.
Daily rhythm (4.5 h): 10-min sync at start → ~3.5 h build → 30 min reviewing the other’s PR
→ 5-line log in docs/journal.md (what I learned, what broke). Keep PRs under ~400 lines.
A change to a shared header ( include/vecdb/ or any module interface) waits for the
other’s approval; any other PR may merge once CI is green, and gets its review in the
other’s next session.
How to read each day. Learn explains the day’s ideas in plain words: what the thing is, why
it matters here, and how much you need to know before you start (the full reading list is in
Section 2). Build and Done when state the deliverables and acceptance checks. Tasks
breaks Build into a checklist you can tick off in order.
