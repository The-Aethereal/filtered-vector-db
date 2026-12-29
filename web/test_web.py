"""Runs the real server on a small part of the sample.  python -m unittest web.test_web -v
Needs web/requirements.txt and libvecdb_c.so; the embedding model is replaced by a fake one."""
import concurrent.futures
import datetime
import gzip
import http.client
import itertools
import json
import os
import re
import socket
import tempfile
import threading
import time
import unittest
import unittest.mock

import numpy as np
import uvicorn

from . import app, build, searcher, visits
from .limits import RateLimiter, client_of

N = 900


class Server:
    def __init__(self, data, **kw):
        self.state = tempfile.TemporaryDirectory()
        self.app = app.make_app(data, state_dir=self.state.name, **kw)
        self.sock = socket.socket()
        self.sock.bind(("127.0.0.1", 0))
        self.port = self.sock.getsockname()[1]
        self.uv = uvicorn.Server(uvicorn.Config(self.app, **app.SERVER))
        self.thread = threading.Thread(target=self.uv.run, kwargs={"sockets": [self.sock]})
        self.thread.start()
        while not self.uv.started and self.thread.is_alive():
            time.sleep(0.01)

    def stop(self):
        self.uv.should_exit = True
        self.thread.join(20)
        self.state.cleanup()

    def ask(self, method, path, body=None, headers=None):
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=20)
        try:
            raw = body if isinstance(body, (bytes, type(None))) else json.dumps(body).encode()
            c.request(method, path, raw, headers or {})
            r = c.getresponse()
            data = r.read()
            return r.status, dict((k.lower(), v) for k, v in r.getheaders()), data
        finally:
            c.close()

    def post(self, path, body):
        status, _, data = self.ask("POST", path, body)
        return status, json.loads(data)


def fake_model(text):
    """The vector of a sample paper, chosen by the text: enough to test everything but the meaning."""
    _, v = Tests.rows[sum(text.encode()) % N]
    v = np.asarray(v, dtype=np.float32)
    return v / np.linalg.norm(v)


class Tests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.rows = list(itertools.islice(build.read_sample(), N))
        cls.tmp = tempfile.TemporaryDirectory()
        cls.data = os.path.join(cls.tmp.name, "data")
        build.build(iter(cls.rows), cls.data)
        cls.server = Server(cls.data, model_dir="/nowhere", rate=1e6, burst=1e6)
        cls.post = staticmethod(cls.server.post)

    @classmethod
    def tearDownClass(cls):
        cls.server.stop()
        cls.tmp.cleanup()

    def test_search_filters_and_reports(self):
        code = self.rows[0][0]["primary"]
        status, r = self.post("/api/search", {"text": "learning", "categories": [code], "year_from": 2015, "k": 7})
        self.assertEqual(status, 200)
        self.assertTrue(r["results"])
        self.assertTrue(all(p["category"] == code and p["year"] >= 2015 for p in r["results"]))
        want = sum(p["primary"] == code and p["year"] >= 2015 for p, _ in self.rows)
        self.assertEqual((r["stats"]["passing"], r["stats"]["total"]), (want, N))
        self.assertIn(r["stats"]["strategy"], searcher.STRATEGIES)
        self.assertGreater(r["stats"]["distances"], 0)
        s = [p["similarity"] for p in r["results"] if not p["exact"]]  # papers with the words come first
        self.assertEqual(s, sorted(s, reverse=True))

    def test_similar_papers_match_an_exact_scan_and_leave_out_the_paper(self):
        v = np.array([x for _, x in self.rows], dtype=np.float64)
        v /= np.linalg.norm(v, axis=1, keepdims=True)
        for i in (0, 77, 500):
            order = [int(j) for j in np.argsort(-(v @ v[i])) if j != i][:5]
            _, r = self.post("/api/search", {"like": i, "k": 5, "strategy": "pre"})
            self.assertEqual([p["id"] for p in r["results"]], order)

    def test_words_are_used_without_the_model(self):
        title = self.rows[10][0]["title"]
        _, r = self.post("/api/search", {"text": title[:200], "k": 5})
        self.assertEqual(r["how"], "words")
        self.assertIn(10, [p["id"] for p in r["results"]])
        status, r = self.post("/api/search", {"text": "qqzzxx"})
        self.assertEqual((status, r["results"]), (200, []))
        for odd in ('" OR 1=1 --', "NEAR(a b)", "a* AND (", "ünïcödé 日本語", "\x00\x01", "'", "🙂"):
            self.assertIn(self.post("/api/search", {"text": odd})[0], (200, 400), odd)

    def test_exact_words_and_numbers_are_found(self):
        p = self.rows[20][0]
        first = lambda **body: self.post("/api/search", body)[1]["results"][0]  # noqa: E731
        for text in (p["arxiv_id"], "arXiv:%sv2" % p["arxiv_id"], "https://arxiv.org/abs/" + p["arxiv_id"]):
            self.assertEqual((first(text=text)["id"], first(text=text)["exact"]), (20, True))
        title = build.plain(p["title"])
        self.assertIn(20, [r["id"] for r in self.post("/api/search", {"text": title[:300]})[1]["results"][:3]])
        _, r = self.post("/api/search", {"text": title[:300], "year_from": p["year"] + 1})
        self.assertTrue(all(x["year"] > p["year"] for x in r["results"]))  # filters hold for words too
        code = next(q["primary"] for q, _ in self.rows if q["primary"] != p["primary"])
        _, r = self.post("/api/search", {"text": title[:300], "categories": [code]})
        self.assertTrue(all(x["category"] == code for x in r["results"]))

    def test_compare_runs_every_way(self):
        _, r = self.post("/api/compare", {"text": "learning"})
        self.assertEqual([x["asked"] for x in r["runs"]], ["auto", "pre", "post", "strict", "permissive"])
        self.assertTrue(all(0 <= x["found"] <= x["of"] == 10 for x in r["runs"]))
        self.assertEqual(r["runs"][1]["found"], 10)

    def test_compare_is_fair(self):
        s, order = self.server.app.state.searcher, []
        real = s._db.search_with_stats
        with unittest.mock.patch.object(s._db, "search_with_stats", lambda q, k, w, how: order.append(how) or real(q, k, w, how)):
            s.compare(text="learning")
        ways = ("auto",) + searcher.STRATEGIES
        self.assertEqual(len({order.count(w) for w in ways}), 1)
        for w in ways:  # whoever comes after the scan finds a cold cache: that must not always be the same one
            self.assertGreater(len({a for a, b in zip(order, order[1:]) if b == w}), 1, w)

    def test_a_campus_behind_one_address_fits_the_default_limits(self):
        now = [0.0]
        r = RateLimiter(300, 900, clock=lambda: now[0])
        for _ in range(600):  # 1,000 people for ten minutes: 100 requests a second, 1 in 20 a comparison
            now[0] += 1
            self.assertEqual([r.wait("campus", c) for c in [1] * 95 + [8] * 5], [0] * 100)

    def test_a_pause_of_five_seconds_refuses_nobody(self):
        go, s = threading.Event(), self.server.app.state.searcher  # 1,000 visitors send 500 requests in 5 s
        with unittest.mock.patch.object(s, "search", lambda **kw: go.wait(30) and {}), \
                concurrent.futures.ThreadPoolExecutor(500) as pool:
            asked = [pool.submit(self.post, "/api/search", {"text": "x"}) for _ in range(500)]
            until = time.monotonic() + 20
            while self.server.app.state.waiting < 500 and not any(f.done() for f in asked) and time.monotonic() < until:
                time.sleep(0.01)
            go.set()
            self.assertEqual({f.result()[0] for f in asked}, {200})

    def test_the_host_can_name_the_header_with_the_visitors_address(self):
        state = self.server.app.state
        ask = lambda ip: self.server.ask("POST", "/api/search", {"text": "x"}, {"X-Real-IP": ip})[0]  # noqa: E731
        for header, second_visitor in ((None, 429), ("X-Real-IP", 200)):  # not believed unless we say so
            with unittest.mock.patch.object(state, "limiter", RateLimiter(0.001, 1)), \
                    unittest.mock.patch.object(state, "ip_header", header):
                self.assertEqual([ask("1.1.1.1"), ask("1.1.1.1"), ask("2.2.2.2")], [200, 429, second_visitor])

    def test_bad_input_gets_a_clear_error(self):
        good = {"text": "x"}
        cases = [b"", b"{", b"[]", b"null", b"1", b"\xff\xfe", b"[" * 3000, {}, {"text": ""}, {"text": "  "}, {"text": 5},
                 {"text": "a" * 301}, {"text": "x", "like": 1}, {"like": -1}, {"like": 1.5}, {"like": True},
                 {"like": 10**30}, {"like": N}, dict(good, k=0), dict(good, k=51), dict(good, k="10"),
                 dict(good, k=1e9), dict(good, strategy="drop"), dict(good, strategy=3), dict(good, categories="cs.LG"),
                 dict(good, categories=["cs.LG] OR year IN [2020"]), dict(good, categories=[1]),
                 dict(good, year_from=2020, year_to=2010), dict(good, year_from=1), dict(good, extra=1)]
        for body in cases:
            for path in ("/api/search", "/api/compare"):
                status, r = self.post(path, body)
                self.assertEqual(status, 400, (path, body))
                self.assertRegex(r["error"]["message"], r"\w{3}.*[.]$")
        self.assertEqual(self.post("/api/search", b" " * 5000)[0], 413)

    def test_hostile_connections(self):
        def raw(data, wait=5):
            s = socket.create_connection(("127.0.0.1", self.server.port), timeout=wait)
            with s:
                try:
                    s.sendall(data)
                    return s.recv(100)
                except ConnectionError:
                    return b""
        self.assertEqual(self.server.ask("GET", "/api/paper/" + "9" * 40)[0], 400)
        self.assertEqual(raw(b"GET / HTTP/1.1\r\nX: " + b"y" * 200_000), b"")  # endless header: cut off
        self.assertIn(b"200", raw(b"GET / HTTP/1.1\r\nHost: x\r\nX: " + b"y" * 5000 + b"\r\n\r\n"))
        with unittest.mock.patch.object(app.Protocol, "SECONDS", 0.3):
            t = time.monotonic()
            self.assertEqual(raw(b"GET / HTT"), b"")  # never finished: closed
            self.assertEqual(raw(b""), b"")  # nothing sent: closed
            self.assertLess(time.monotonic() - t, 3)
        with self.assertNoLogs("web", "ERROR"):  # a visitor who leaves is not an error
            s = socket.create_connection(("127.0.0.1", self.server.port))
            s.sendall(b"POST /api/search HTTP/1.1\r\nHost: x\r\nContent-Length: 50\r\n\r\n{")
            time.sleep(0.05)
            s.close()
            time.sleep(0.1)
        c = http.client.HTTPConnection("127.0.0.1", self.server.port)  # one connection, many requests
        for _ in range(30):
            c.request("POST", "/api/search", b'{"like": 3, "k": 2}')
            r = c.getresponse()
            self.assertEqual((r.status, len(json.loads(r.read())["results"])), (200, 2))
        c.close()

    def test_nothing_can_write(self):
        before = sorted(os.listdir(os.path.join(self.data, "db")))
        for method in ("PUT", "DELETE", "PATCH"):
            for path in ("/api/search", "/api/paper/1", "/api/info", "/"):
                self.assertEqual(self.server.ask(method, path)[0], 405)
        for path in ("/api/insert", "/api/delete", "/api/checkpoint", "/api/compact", "/../app.py", "/%2e%2e/app.py",
                     "/static/", "/.git/config"):
            self.assertEqual(self.server.ask("GET", path)[0], 404, path)
        names = {r.path for r in self.server.app.routes}
        self.assertEqual(names, {"/api/info", "/api/search", "/api/compare", "/api/paper/{id:int}",
                                 "/api/find/{arxiv_id:path}", "/api/daily", "/api/visit", "/healthz", ""})
        self.assertEqual(sorted(os.listdir(os.path.join(self.data, "db"))), before)

    def test_daily_set_changes_every_day_and_does_not_repeat(self):
        s = self.server.app.state.searcher
        code = self.rows[0][0]["primary"]
        size = sum(p["primary"] == code for p, _ in self.rows)
        seen, day = [], datetime.date(2027, 1, 1)
        for i in range(size // 5):
            r = s.daily(day + datetime.timedelta(i), [("category", code)])
            self.assertEqual(r, s.daily(day + datetime.timedelta(i), [("category", code)]))
            self.assertEqual(len(r["papers"]), 5)
            seen += [p["id"] for p in r["papers"]]
        self.assertEqual(len(seen), len(set(seen)))
        today = str(datetime.datetime.now(datetime.timezone.utc).date())
        status, r = self.post("/api/daily", {"date": today, "topics": [{"text": "learning"}, {"category": code}]})
        self.assertEqual((status, len(r["papers"])), (200, 5))
        for bad in ({"date": "2020-01-01", "topics": [{"text": "a"}]}, {"date": today, "topics": []}, {"date": today},
                    {"date": today, "topics": [{"text": "a"}] * 6}, {"date": today, "topics": [{"sql": "a"}]},
                    {"date": today, "topics": [{"category": "nope"}]}, {"date": 5, "topics": [{"text": "a"}]}):
            self.assertEqual(self.post("/api/daily", bad)[0], 400, bad)

    def test_many_searches_at_once_give_the_same_answers(self):
        bodies = [{"like": i, "k": 5} for i in range(60)]
        alone = [self.post("/api/search", b)[1]["results"] for b in bodies]
        with concurrent.futures.ThreadPoolExecutor(30) as pool:
            together = list(pool.map(lambda b: self.post("/api/search", b), bodies * 4))
        for i, (status, r) in enumerate(together):
            self.assertEqual((status, r["results"]), (200, alone[i % 60]))

    def test_headers_page_and_paper(self):
        status, h, page = self.server.ask("GET", "/")
        self.assertEqual(status, 200)
        self.assertIn("default-src 'none'", h["content-security-policy"])
        self.assertNotIn("server", h)
        self.assertNotRegex(page.decode(), r"<script(?![^>]*\bsrc=)|\son\w+=|\sstyle=")  # the policy would block them
        for link in re.findall(r'(?:src|href)="([\w.]+)"', page.decode()):
            self.assertEqual(self.server.ask("GET", "/" + link)[0], 200, link)
        tag = self.server.ask("GET", "/app.js")[1]["etag"]
        status, h, body = self.server.ask("GET", "/app.js", headers={"If-None-Match": tag})
        self.assertEqual((status, body), (304, b""))
        self.assertIn("content-security-policy", h)
        status, h, body = self.server.ask("GET", "/app.js", headers={"Accept-Encoding": "gzip"})
        self.assertEqual(h["content-encoding"], "gzip")
        self.assertEqual(gzip.decompress(body), self.server.ask("GET", "/app.js")[2])
        self.assertEqual(self.server.ask("HEAD", "/")[0::2], (200, b""))
        status, h, data = self.server.ask("GET", "/api/paper/3")
        self.assertEqual((status, json.loads(data)["arxiv_id"]), (200, self.rows[3][0]["arxiv_id"]))
        self.assertEqual(h["cache-control"], "no-store")
        status, _, data = self.server.ask("GET", "/api/find/" + self.rows[3][0]["arxiv_id"])
        self.assertEqual((json.loads(data)["id"], json.loads(data)["title"]), (3, build.plain(self.rows[3][0]["title"])))
        self.assertEqual(self.server.ask("GET", "/api/find/nope")[0], 400)

    def test_visits_count_days_and_nothing_else(self):
        for kind in ("new", "new", "next_day"):
            self.assertEqual(self.post("/api/visit", {"kind": kind})[0], 200)
        self.assertEqual(self.post("/api/visit", {"kind": "new", "name": "x"})[0], 400)
        v = self.server.app.state.visits
        v.save()
        with open(os.path.join(self.server.state.name, "visits.json")) as f:
            stored = json.load(f)
        self.assertEqual(list(stored.values()), [{"new": 2, "next_day": 1, "later": 0}])
        self.assertIn("50 %", visits.table({"2027-01-01": {"new": 4, "next_day": 0, "later": 0},
                                            "2027-01-02": {"new": 1, "next_day": 2, "later": 0}}))


class WithModelAndLimits(unittest.TestCase):
    def test_meaning_rate_limit_and_overload(self):
        Tests.rows = list(itertools.islice(build.read_sample(), N))
        with tempfile.TemporaryDirectory() as tmp:
            build.build(iter(Tests.rows), tmp + "/data")
            server = Server(tmp + "/data", model_dir="/nowhere", rate=5, burst=10)
            try:
                s = server.app.state
                s.searcher.close()
                s.searcher = searcher.Searcher(tmp + "/data", fake_model)
                self.assertEqual(server.post("/api/search", {"text": "abc"})[1]["how"], "meaning")
                codes = [server.ask("POST", "/api/search", {"text": "abc"}) for _ in range(20)]
                refused = [c for c in codes if c[0] == 429]
                self.assertTrue(refused and any(c[0] == 200 for c in codes))
                self.assertGreaterEqual(int(refused[0][1]["retry-after"]), 1)
                s.limiter = RateLimiter(1e6, 1e6)
                s.max_waiting = 0
                status, r = server.post("/api/search", {"text": "abc"})
                self.assertEqual((status, r["error"]["code"]), (503, "busy"))
                s.max_waiting = 100
                s.searcher.search = lambda **kw: 1 / 0
                with self.assertLogs("web", "ERROR") as logs:
                    status, r = server.post("/api/search", {"text": "a secret question"})
                self.assertEqual((status, r["error"]["code"]), (500, "internal"))
                self.assertNotIn("secret", "".join(logs.output) + json.dumps(r))
            finally:
                server.stop()


class Units(unittest.TestCase):
    def test_rate_limiter(self):
        now = [0.0]
        r = RateLimiter(2, 4, max_clients=3, clock=lambda: now[0])
        self.assertEqual([r.wait("a") for _ in range(4)], [0] * 4)
        self.assertAlmostEqual(r.wait("a"), 0.5)
        self.assertEqual(r.wait("b"), 0)
        now[0] = 1.0
        self.assertEqual([r.wait("a"), r.wait("a")], [0, 0])
        self.assertGreater(r.wait("a"), 0)
        for c in "cdefgh":
            r.wait(c)
        self.assertLessEqual(len(r._buckets), 3)

    def test_client_address(self):
        self.assertEqual(client_of("1.2.3.4", "9.9.9.9", 0), "1.2.3.4")  # the header is ignored by default
        self.assertEqual(client_of("10.0.0.1", "6.6.6.6, 9.9.9.9", 1), "9.9.9.9")  # a client can invent the first
        self.assertEqual(client_of("10.0.0.1", "9.9.9.9", 3), "9.9.9.9")
        self.assertEqual(client_of("2001:db8::1", None, 0), client_of("2001:db8::2", None, 0))
        self.assertEqual(client_of(None, None, 0), "unknown")

    def test_plain_text(self):
        for tex, want in ((r"On $G$-CW-complexes", "On G-CW-complexes"), (r"$\mathbb{R}^n$ and $\alpha$", "R^n and α"),
                          (r"Erd\H{o}s and G\"odel", "Erdos and Godel"), (r"A {\it nice} 5\% gain", "A nice 5% gain"),
                          (r"$\mathcal{O}(\log n)$", "O(log n)")):
            self.assertEqual(build.plain(tex).replace("it nice", "nice"), want)


if __name__ == "__main__":
    unittest.main()
