# The paper search site

A small web app over the vecdb Python binding: describe an idea, get the closest arXiv papers, and see how the database
found them. `app.py` is the HTTP server, `searcher.py` the queries, `static/` the page (no framework, no build step).

## Run it

```bash
./run_site.sh                 # from the repository root; then open http://localhost:8000
```

It builds the engine, installs Python packages into `web/var/venv`, indexes the bundled sample (9,762 papers, 8 MB) and
downloads a 23 MB language model. No login. With `--no-model`, or if the download fails, free text is matched by words;
"More like this" works either way.

In WSL, if the browser on Windows cannot open the page on a port you chose, Windows may have reserved that port
(`netsh interface ipv4 show excludedportrange protocol=tcp` lists them): choose another with `--port`.

With Docker only:

```bash
docker build -f web/Dockerfile -t vecdb-site .
docker run --rm -p 8000:8000 vecdb-site
```

## Put it online

### On Railway (simplest)

`railway.json` in the repository tells Railway how to build and check the site. Prices and limits are from its documentation of 29 December 2026.

1. Sign in at railway.com with GitHub. A new account gets a 30-day trial without a card. Afterwards the free plan lets the site sleep when nobody
   uses it, and the next visitor waits for it to start; the Hobby plan (5 dollars a month) keeps it awake.
2. **New Project → GitHub repo →** this repository, branch `main`, **Add variables**: `VECDB_WEB_IP_HEADER` = `X-Real-IP`. Deploy.
3. **Settings:** one replica, serverless off, the region nearest to your visitors.
4. **Settings → Networking → Generate Domain.** That address has HTTPS.
5. To keep the visit counts across updates, attach a volume at `/state` and add the variable `RAILWAY_RUN_UID` = `0` (volumes belong to root).
6. Check it as below. Every push to `main` that touches the site or the engine deploys again.

### On any other host

Any host that runs a container works. It needs **one** instance, because the engine allows one process per database, and 512 MB of memory
for the sample or 1 GB for 100,000 papers.

1. Build and run the image as above. `PORT` is respected.
2. Put HTTPS in front. Most hosts do it for you; on your own machine use Caddy: `caddy reverse-proxy --from
   papers.example.org --to :8000`.
3. Tell the site where the visitor's address is, otherwise everybody shares one rate limit. If the host documents a header that it always sets itself,
   name it in `VECDB_WEB_IP_HEADER`. If it uses `X-Forwarded-For`, set `VECDB_WEB_PROXIES` to the number of proxies (Caddy alone: 1).
   Set neither without a proxy: visitors could forge the header.
4. Keep `/state` on a volume, so that the visit counts survive an update: `-v site-state:/state`.

### Check it

```bash
curl https://your-site/healthz                                                   # {"ok":true,"papers":9762}
python3 -m web.loadtest --url https://your-site --users 100 --minutes 1          # then 1000 users, 10 minutes
```

Search once on a phone, too. The load test must end with "errors: none". Its times include the way to the server ("network" in the first line); the
second line is the server's own share. If "this computer was late" by more than about 100 ms, use a faster computer. On a connection that loses
packets a few requests fail without any fault of the site: repeat it from another network. The next day, inside the container, `/venv/bin/python -m web.visits /state/visits.json` shows
how many visitors came back.

To update, build the new image and restart: starting takes about a second, and nothing but `/state` needs to be kept.

| Variable | Default | Meaning |
|---|---|---|
| `PORT` | 8000 | |
| `VECDB_WEB_DATA` | `web/var/sample` | directory made by `web.build` |
| `VECDB_WEB_MODEL` | `web/var/model` | directory made by `web.embed` |
| `VECDB_WEB_STATE` | `web/var/state` | where the visit counts are kept |
| `VECDB_WEB_PROXIES` | 0 | trusted proxies in front that add to `X-Forwarded-For` |
| `VECDB_WEB_IP_HEADER` | none | header in which the host puts the visitor's address |
| `VECDB_WEB_RATE`, `VECDB_WEB_BURST` | 300, 900 | requests per second and at once, per address (a comparison counts as 8). High on purpose: a whole campus can share one address, and 1,000 active visitors need about 140 |
| `VECDB_WEB_THREADS` | up to 8 | searches that run at the same time |
| `VECDB_WEB_QUEUE` | 1024 | requests that may wait before the site answers "busy": what 1,000 active visitors send in ten seconds |

## More papers

`docs/arxiv_dataset.md` describes how to embed any part of arXiv. Then:

```bash
python -m web.build --source data/arxiv/d100k --out web/var/full      # 100,000 papers: about a minute
VECDB_WEB_DATA=web/var/full python -m web.app
docker run --rm -p 8000:8000 -v "$PWD/web/var/full:/data" -e VECDB_WEB_DATA=/data vecdb-site   # must be writable for uid 10001
```

## What it can and cannot do

- **Read-only.** No endpoint inserts, deletes, checkpoints or compacts (`test_nothing_can_write`).
- **Limits.** 4 KB per request, 300 characters per search, `k` up to 50, a rate limit per address and a bounded queue.
- **Privacy.** No cookies and no access log. Search text is held in memory for repeats and never written. Visits are counted as
  one of three words per day (`visits.py`).

| Endpoint | Body | |
|---|---|---|
| `POST /api/search` | `text` or `like` (paper number), `categories`, `year_from`, `year_to`, `k`, `strategy` | results and what the search did |
| `POST /api/compare` | the same without `strategy` | every strategy on one question |
| `POST /api/daily` | `date`, `topics` | five papers for a day |
| `GET /api/info`, `/api/paper/N`, `/api/find/ARXIV_ID`, `/healthz` | | |
| `POST /api/visit` | `kind` | adds one to today's count |

## Load test

1,000 simulated visitors, each opening the page and then searching about every ten seconds; client and server on the laptop from
`results/v1.1/README.md`. No error in any of these:

| | searches | median | 95 % under | 99 % under | slowest |
|---|---|---|---|---|---|
| 100,000 papers, ten minutes | 57,128 (and 2,887 comparisons) | 3.9 ms | 6.9 ms | 9.7 ms | 43 ms |
| Docker with 1 CPU and 0.5 GB behind an HTTPS proxy, bundled papers, 40 s | 2,863 | 8.3 ms | 80 ms | 104 ms | 187 ms |
| Docker with 1 CPU and 1 GB, bundled papers, 40 s | 2,892 | 3.6 ms | 7.9 ms | 32 ms | 102 ms |
| Docker with 1 CPU and 1 GB, 100,000 papers, 40 s | 2,819 | 6.3 ms | 396 ms | 594 ms | 680 ms |

**The live site** (Railway, Singapore), tested from GitHub's machines in the United States on 29 December 2026: 1,000 visitors for ten minutes, 55,485
searches, 2,754 comparisons and 5,000 page files, no error. Searches: median 256 ms, 95 % under 431 ms, 99 % under 1.3 s; about 240 ms of each is the
distance. The server's own share: median 7.8 ms, 95 % under 87 ms. The slow 1 % came in a few spells of 5 to 15 seconds.

The server needed 170 MB with the bundled papers and up to 730 MB while loading 100,000. A rented CPU is slower than this laptop's, so run the test
against your own host before you announce the site.

An earlier ten-minute run, while other work ran on the laptop, had a pause of about 3 seconds. 55 of 59,870 requests were then refused as
"busy". The limit was too low for what piles up in a pause; now a server frozen for 5 seconds refuses nobody.

Tests: `python -m unittest web.test_web`. Load: `python -m web.loadtest --users 1000 --minutes 10`.
