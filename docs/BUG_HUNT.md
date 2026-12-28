# Bug hunt for v1.1

The whole project, used as a confused visitor, a hostile one and a careless programmer. Ranked by what it does to a user.
Engine, CLI and Python checks repeat with `python3 scripts/bug_hunt.py --lib build/release/libvecdb_c.so --cli build/release/vecdb`
(half a minute); the site's are in `web/test_web.py`.

| # | Bug | How to reproduce | Effect | Status |
|---|---|---|---|---|
| 1 | A NUL character cut a filter short in Python | `db.search(q, 10, "a = 1\0 AND b = 2")` | rows that the filter excludes were returned, without an error | fixed; `test_text_is_never_cut_short_or_ignored` |
| 2 | The CLI ignored a flag it did not know | `vecdb search --filtr "a = 1" ...` | a search without the filter that was asked for | fixed; `cli_smoke.sh` |
| 3 | The per-address limit refused visitors who share an address | `web.loadtest --users 1000` from one machine: 346 of 1,647 searches refused | a class behind one campus network could not use the site | fixed: higher limit, cheap requests are not counted |
| 4 | Unfinished requests stayed open for ever | open 1,500 connections, send half a request on each, wait 25 s: none closed | one client could take all connections | fixed: 10 s for headers, 10 s for the body |
| 5 | Request headers could grow without limit | send `X: yyyy...` and never stop | memory use without limit | fixed: 36 KB, then the connection is closed |
| 6 | Damaged or old data in the browser stopped the page | set `steps` to `null` in localStorage | no topics, no steps until the visitor cleared the data | fixed: only entries of the right form are read |
| 7 | "More like this" links held our internal number | save such a link, rebuild with other papers | the link opened a different paper | fixed: links hold the arXiv id |
| 8 | An attribute name was cut at a NUL character | `VecDB(path, 2, ["year\0x"])` stored `year` | wrong name without an error | fixed |
| 9 | Python ignored a filter of a wrong type | `db.search(q, 10, [])` or `0` | all rows were returned | fixed: `VecDBError` |
| 10 | Wrong argument types raised `AttributeError` | `db.insert(1, v, "x")`, `VecDB(p, 2, [1])` | a confusing message | fixed: `VecDBError` that says what is expected |
| 11 | A paper number above 2^63 was a server error | `GET /api/paper/999...` (40 digits) | status 500 and a stack trace in the log | fixed: status 400 |
| 12 | A visitor who closed the page was logged as a crash | send half a body, disconnect | 750 stack traces in one test hid real errors | fixed |
| 13 | A second copy of the site died with a stack trace | start it twice | the reason was hard to find | fixed: "in use: the site is probably already running" |
| 14 | An address with an unknown topic or year showed an error | `/#q=x&topic=nope&from=abc` | an old link looked broken | fixed: unknown values are ignored |
| 15 | The CLI cut a non-ASCII character in half in its message | `--filter "é"` | unreadable error | fixed |

Findings 1 to 4 and 13 of the v1.0.1 review were fixed before this hunt (CHANGELOG).

## What held

| Attack | Result |
|---|---|
| Disk full during inserts, during a checkpoint and on reopen (32 MB tmpfs) | 17,066 of 17,066 acknowledged rows recovered; a checkpoint that does not fit is refused, leaves no `snap.tmp` and the database stays usable |
| 12 x `kill -9` with 4 searching threads and a writer | every acknowledged change kept, every result passes its filter |
| 3 x `kill -9` of the site under load | ready again within a second |
| One database opened twice, in one process and in two | refused both times |
| 1,500 random filters, four levels deep | the same rows as evaluating them in Python |
| 20,000 random and 2 enormous filter texts; 320 broken CLI commands; 418 wrong Python arguments | an error each time, no crash |
| Script in a search text, path traversal, garbage, chunked bodies, 1 MB headers, 999 MB `Content-Length` | no effect on other visitors |
| 1,500 random questions with random filters on the site's data, planner against exact scan | 99.88 % of the exact results, never below 8 of 10 |

## Known, not changed

- After a write fails (disk full, I/O error) the database refuses searches too, until it is reopened. That is the documented
  rule (DURABILITY.md section 2): simple, and it never answers from a state whose log is in doubt. The site only reads, so it is not affected.
- A checkpoint needs room for one more snapshot next to the two that are kept. If it does not fit it is refused, and nothing is lost.
- `True` counts as the number 1 in Python, as everywhere in the language.
- Behind no proxy, one address may hold many finished connections open for 15 s each. Put the site behind the host's proxy.
