"""Simulated visitors: each opens the page, then searches about every 10 seconds, like a person would.

    python -m web.loadtest --url http://127.0.0.1:8000 --users 1000 --minutes 10      (or --url https://your-site)

Different texts, filters and "more like this"; one search in 20 is a comparison. Users start spread over one
interval and keep their connection open, as browsers do. Prints the times seen by the client, how much of a search was the
server's own work, and every answer that was not 200. Standard library only."""
import argparse
import asyncio
import collections
import gzip
import json
import random
import re
import resource
import ssl
import time
import urllib.parse

WORDS = """robot learning protein network graph climate traffic music language vision quantum optimal random stochastic
brain neural disease epidemic security privacy software database query image speech signal market game social media
fluid turbulence laser optics cancer scan translation prime number tree matrix equation storm flood battery drone""".split()


class Browser:
    """One visitor's connection. If the server closed it since the last request, the request goes out on a new one."""

    def __init__(self, host, port, tls):
        self.to, self.writer = dict(host=host, port=port, ssl=tls, server_hostname=host if tls else None), None

    async def ask(self, method, path, body=None):
        data = json.dumps(body).encode() if body is not None else b""
        head = ("%s %s HTTP/1.1\r\nHost: %s\r\nAccept-Encoding: gzip\r\nContent-Length: %d\r\n\r\n"
                % (method, path, self.to["host"], len(data))).encode()
        while True:
            used = self.writer is not None
            try:
                if not used:
                    self.reader, self.writer = await asyncio.open_connection(**self.to)
                self.writer.write(head + data)
                await self.writer.drain()
                answer = (await self.reader.readuntil(b"\r\n\r\n")).lower()
                break
            except (OSError, asyncio.IncompleteReadError):
                self.close()
                if not used:
                    raise
        length = re.search(rb"content-length: (\d+)", answer)
        if length:
            raw = await self.reader.readexactly(int(length.group(1)))
        else:  # chunks: a size in hexadecimal, that many bytes, an empty line; a size of 0 ends it
            raw = b""
            while size := int(await self.reader.readline(), 16):
                raw += (await self.reader.readexactly(size + 2))[:-2]
            await self.reader.readline()
        if b"content-encoding: gzip" in answer:
            raw = gzip.decompress(raw)
        return int(answer.split(b" ", 2)[1]), raw

    def close(self):
        if self.writer:
            self.writer.close()
        self.writer = None


async def user(i, a, end, out, own):
    rng, browser = random.Random(i), Browser(*a.site)

    async def timed(kind, *what):
        t = time.perf_counter()
        try:
            async with asyncio.timeout(30):
                status, raw = await browser.ask(*what)
            if kind == "search" and status == 200:
                own.append(json.loads(raw)["total_ms"])
        except (OSError, EOFError, TimeoutError, ValueError) as e:
            status = type(e).__name__
            browser.close()
        out[kind].append((time.perf_counter() - t, status, t))

    await asyncio.sleep(rng.uniform(0, a.every))
    for path in ("/", "/style.css", "/app.js", "/map.json", "/api/info"):
        await timed("page", "GET", path)
    while time.monotonic() < end:
        body = {"text": " ".join(rng.sample(WORDS, rng.randint(2, 5)))}
        if rng.random() < 0.2:
            body = {"like": rng.randrange(a.papers)}
        if rng.random() < 0.4:
            body["year_from"] = rng.randint(2010, 2024)
        if rng.random() < 0.05:
            await timed("compare", "POST", "/api/compare", body)
        else:
            await timed("search", "POST", "/api/search", body)
        await asyncio.sleep(rng.uniform(0.5, 1.5) * a.every)
    browser.close()


async def watch_this_computer(worst):
    """How late this computer runs its own work. If that is much, the test measures the computer and not the site."""
    while True:
        t = time.perf_counter()
        await asyncio.sleep(0.05)
        worst.append((time.perf_counter() - t - 0.05) * 1000)


async def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--url", default="http://127.0.0.1:8000")
    ap.add_argument("--users", type=int, default=1000)
    ap.add_argument("--minutes", type=float, default=10)
    ap.add_argument("--every", type=float, default=10, help="mean seconds between two searches of one user")
    a = ap.parse_args()
    soft, hard = resource.getrlimit(resource.RLIMIT_NOFILE)
    resource.setrlimit(resource.RLIMIT_NOFILE, (min(65536, hard), hard))
    u = urllib.parse.urlsplit(a.url)
    tls = ssl.create_default_context() if u.scheme == "https" else None
    a.site = u.hostname, u.port or (443 if tls else 80), tls
    first, empty = Browser(*a.site), []
    for _ in range(10):
        t = time.perf_counter()
        _, raw = await first.ask("GET", "/healthz")
        empty.append((time.perf_counter() - t) * 1000)
    first.close()
    a.papers = json.loads(raw)["papers"]
    out, own, behind = collections.defaultdict(list), [], []
    t0, start = time.monotonic(), time.perf_counter()
    watch = asyncio.create_task(watch_this_computer(behind))
    await asyncio.gather(*(user(i, a, t0 + a.minutes * 60, out, own) for i in range(a.users)))
    watch.cancel()
    took = time.monotonic() - t0
    print("%d users, %d papers, %.1f minutes, network %.1f ms" % (a.users, a.papers, took / 60, sorted(empty)[5]))
    own.sort()
    print("a search on the server itself: median %.1f  p95 %.1f  p99 %.1f  worst %.1f ms;   this computer was late by up to %.0f ms"
          % (*(own[int(q * len(own))] for q in (.5, .95, .99)), own[-1], max(behind)))
    failed = 0
    for kind, rows in sorted(out.items()):
        ms = sorted(t * 1000 for t, _, _ in rows)
        bad = collections.Counter(s for _, s, _ in rows if s != 200)
        failed += sum(bad.values())
        at = lambda q: ms[min(len(ms) - 1, int(q * len(ms)))]  # noqa: E731
        print("%-8s %7d requests %6.1f/s   median %6.1f  p95 %6.1f  p99 %6.1f  worst %7.1f ms   errors: %s"
              % (kind, len(ms), len(ms) / took, at(.5), at(.95), at(.99), ms[-1], dict(bad) or "none"))
    late = collections.Counter(int(when - start) // 5 * 5 for rows in out.values() for t, s, when in rows if t > .5 or s != 200)
    print("over 500 ms or refused, by second of the test:", dict(sorted(late.items())) or "none")
    raise SystemExit(1 if failed else 0)


if __name__ == "__main__":
    asyncio.run(main())
