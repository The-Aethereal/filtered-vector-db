"""Simulated visitors: each opens the page, then searches about every 10 seconds, like a person would.

    python -m web.loadtest --url http://127.0.0.1:8000 --users 1000 --minutes 10      (or --url https://your-site)

Different texts, filters and "more like this"; one search in 20 is a comparison. Users start spread over one
interval. Prints the times seen by the client, and every answer that was not 200. Each request opens its own connection, which a
browser does not: "network" is what that costs, measured with an empty request. Standard library only."""
import argparse
import asyncio
import collections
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


async def request(host, port, method, path, body=None, tls=None):
    data = json.dumps(body).encode() if body is not None else b""
    reader, writer = await asyncio.open_connection(host, port, ssl=tls, server_hostname=host if tls else None)
    try:
        writer.write(("%s %s HTTP/1.1\r\nHost: %s\r\nContent-Length: %d\r\nConnection: close\r\n\r\n"
                      % (method, path, host, len(data))).encode() + data)
        await writer.drain()
        raw = await reader.read()
    finally:
        writer.close()
    return int(raw.split(b" ", 2)[1]), raw


async def user(i, a, host, port, end, out):
    rng = random.Random(i)

    async def timed(kind, *what):
        t = time.perf_counter()
        try:
            async with asyncio.timeout(30):
                status, _ = await request(host, port, *what, tls=a.tls)
        except (OSError, TimeoutError, IndexError, ValueError) as e:
            status = type(e).__name__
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
    a.tls = ssl.create_default_context() if u.scheme == "https" else None
    host, port = u.hostname, u.port or (443 if a.tls else 80)
    empty = []
    for _ in range(10):
        t = time.perf_counter()
        _, raw = await request(host, port, "GET", "/healthz", tls=a.tls)
        empty.append((time.perf_counter() - t) * 1000)
    a.papers = int(re.search(rb'"papers":\s*(\d+)', raw).group(1))  # a proxy may send the body in chunks
    out = collections.defaultdict(list)
    t0, start = time.monotonic(), time.perf_counter()
    await asyncio.gather(*(user(i, a, host, port, t0 + a.minutes * 60, out) for i in range(a.users)))
    took = time.monotonic() - t0
    print("%d users, %d papers, %.1f minutes, network %.1f ms" % (a.users, a.papers, took / 60, sorted(empty)[5]))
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
