"""The paper search site: an HTTP API over the Python binding, and the files in static/.

    python -m web.app [--host 127.0.0.1] [--port 8000] [--data web/var/sample]

Nothing here can change the database: there is no endpoint that inserts, deletes, checkpoints or
compacts. The settings are environment variables, see web/README.md. One process serves the site:
the engine allows one process per directory, and searches run on several threads outside Python's lock."""
import argparse
import asyncio
import contextlib
import gzip
import hashlib
import json
import logging
import math
import os
import resource
import time

import anyio
import uvicorn
from starlette.applications import Starlette
from starlette.middleware import Middleware
from starlette.middleware.gzip import GZipMiddleware
from starlette.exceptions import HTTPException
from starlette.requests import ClientDisconnect, Request
from starlette.responses import JSONResponse, Response
from starlette.routing import Mount, Route
from uvicorn.protocols.http.httptools_impl import HttpToolsProtocol

from . import embed
from .limits import RateLimiter, client_of
from .searcher import STRATEGIES, BadRequest, Searcher, VecDBError, check_date
from .visits import KINDS, Visits

HERE = os.path.dirname(os.path.abspath(__file__))
MAX_BODY = 4096
MAX_TEXT = 300
MAX_K = 50
MAX_TOPICS = 5
SOURCE = "https://github.com/The-Aethereal/filtered-vector-db"
log = logging.getLogger("web")


def env_int(name, default):
    return int(os.environ.get(name, default))


class Busy(Exception):
    pass


class TooLarge(Exception):
    pass


class TooSlow(Exception):
    pass


class Protocol(HttpToolsProtocol):
    """uvicorn's HTTP parser waits for ever for the end of the request headers and lets them grow without
    limit. This gives each request 10 seconds and 32 KB for them."""
    SECONDS, BYTES = 10, 32 * 1024
    _timer = None
    _seen = 0

    def data_received(self, data):
        if self._timer is None:
            self._timer = self.loop.call_later(self.SECONDS, self.transport.abort)
        if self._timer is not True:
            self._seen += len(data)
            if self._seen > self.BYTES + MAX_BODY:
                return self.transport.abort()
        super().data_received(data)

    def on_headers_complete(self):
        self._timer.cancel()
        self._timer = True  # reading the body has its own limits: read_json
        super().on_headers_complete()

    def on_response_complete(self):
        self._timer, self._seen = None, 0
        super().on_response_complete()

    def connection_made(self, transport):
        super().connection_made(transport)
        self._timer = self.loop.call_later(self.SECONDS, transport.abort)

    def connection_lost(self, exc):
        if self._timer not in (None, True):
            self._timer.cancel()
        super().connection_lost(exc)


def error(status, code, message, **headers):
    return JSONResponse({"error": {"code": code, "message": message}}, status,
                        {k.replace("_", "-"): str(v) for k, v in headers.items()})


# ---- checking input ----
async def read_json(request):
    body = b""
    try:
        async with asyncio.timeout(10):
            async for chunk in request.stream():
                body += chunk
                if len(body) > MAX_BODY:
                    raise TooLarge
    except TimeoutError:
        raise TooSlow from None
    try:
        data = json.loads(body)
    except (ValueError, RecursionError):
        raise BadRequest("The request body must be JSON.") from None
    if not isinstance(data, dict):
        raise BadRequest("The request body must be a JSON object.")
    return data


def take_int(data, name, lo, hi, default=None):
    v = data.pop(name, None)
    if v is None:
        return default
    if type(v) is not int or not lo <= v <= hi:
        raise BadRequest("%s must be a whole number from %d to %d." % (name, lo, hi))
    return v


def take_text(data, name):
    v = data.pop(name, None)
    if v is None:
        return None
    if not isinstance(v, str):
        raise BadRequest("%s must be text." % name)
    v = " ".join(v.encode("utf-8", "ignore").decode().replace("\0", " ").split())
    if len(v) > MAX_TEXT:
        raise BadRequest("Please shorten your search to %d characters (it has %d)." % (MAX_TEXT, len(v)))
    return v


def nothing_left(data):
    if data:
        raise BadRequest("Unknown field: %s." % str(next(iter(data)))[:40])


def question(data):
    """The fields that search and compare share."""
    text = take_text(data, "text")
    like = take_int(data, "like", 0, 2**32 - 1)
    if (like is None) == (not text):
        raise BadRequest("Type what you are looking for, or pick a paper to find similar ones.")
    categories = data.pop("categories", None) or []
    if not isinstance(categories, list) or len(categories) > 60 or not all(isinstance(c, str) for c in categories):
        raise BadRequest("categories must be a list of topic codes.")
    return {"text": text if like is None else None, "like": like, "categories": categories,
            "year_from": take_int(data, "year_from", 1900, 2100), "year_to": take_int(data, "year_to", 1900, 2100),
            "k": take_int(data, "k", 1, MAX_K, 10)}


# ---- endpoints ----
def endpoint(cost):
    """Wraps a handler with the rate limit and turns every failure into a clear JSON error."""
    def wrap(handler):
        async def run(request):
            s = request.app.state
            peer = (s.ip_header and request.headers.get(s.ip_header)) or (request.client and request.client.host)
            who = client_of(peer, request.headers.get("x-forwarded-for"), s.proxies)
            wait = s.limiter.wait(who, cost) if cost else 0
            if wait:
                return error(429, "too_many_requests", "That was a lot of requests. Please try again in a moment.",
                             Retry_After=math.ceil(wait))
            try:
                return JSONResponse(await handler(request), headers={"Cache-Control": "no-store"})
            except BadRequest as e:
                return error(400, "bad_request", str(e))
            except TooLarge:
                return error(413, "too_large", "The request is too large.", Connection="close")
            except TooSlow:
                return error(408, "too_slow", "The request took too long to arrive.", Connection="close")
            except ClientDisconnect:
                return error(400, "gone", "The client went away.")  # nobody is there to read it
            except Busy:
                return error(503, "busy", "The site is very busy right now. Please try again in a few seconds.",
                             Retry_After=3)
            except Exception:  # the details go to the log, never to the visitor or with their search text
                log.exception("%s failed", request.url.path)
                return error(500, "internal", "Something went wrong on our side. Please try again.")
        return run
    return wrap


async def on_thread(state, call, *args, **kwargs):
    """Runs blocking work on the pool. When too much is already waiting it is kinder to say so at once."""
    if state.waiting >= state.max_waiting:
        raise Busy
    state.waiting += 1
    try:
        return await anyio.to_thread.run_sync(lambda: call(*args, **kwargs), limiter=state.pool)
    finally:
        state.waiting -= 1


@endpoint(cost=0)  # a constant answer: a whole class opening the page must not use up its limit
async def info(request):
    return dict(request.app.state.searcher.info, source=SOURCE, limits={"k": MAX_K, "text": MAX_TEXT})


@endpoint(cost=1)
async def search(request):
    data = await read_json(request)
    q = question(data)
    strategy = data.pop("strategy", None) or "auto"
    if strategy not in STRATEGIES + ("auto",):
        raise BadRequest("strategy must be auto, %s." % ", ".join(STRATEGIES))
    nothing_left(data)
    t0 = time.perf_counter()
    out = await on_thread(request.app.state, request.app.state.searcher.search, strategy=strategy, **q)
    out["total_ms"] = round((time.perf_counter() - t0) * 1000, 2)
    return out


@endpoint(cost=8)  # twenty-five searches, five or more of them exact scans
async def compare(request):
    data = await read_json(request)
    q = question(data)
    nothing_left(data)
    return await on_thread(request.app.state, request.app.state.searcher.compare, **q)


@endpoint(cost=1)
async def paper(request):
    i = request.path_params["id"]
    found = i < 2**32 and await on_thread(request.app.state, request.app.state.searcher.papers, [i])
    if not found:
        raise BadRequest("There is no paper with this number here.")
    return found[0]


@endpoint(cost=1)
async def find(request):
    """The paper with this arXiv id. Links and the map use that id: our numbers change with the collection."""
    i = await on_thread(request.app.state, request.app.state.searcher.find, request.path_params["arxiv_id"])
    if i is None:
        raise BadRequest("This paper is not in the collection.")
    return (await on_thread(request.app.state, request.app.state.searcher.papers, [i]))[0]


@endpoint(cost=2)
async def daily(request):
    data = await read_json(request)
    date = check_date(data.pop("date", None))
    raw = data.pop("topics", None)
    nothing_left(data)
    if not isinstance(raw, list) or not 1 <= len(raw) <= MAX_TOPICS:
        raise BadRequest("Choose between 1 and %d topics." % MAX_TOPICS)
    topics = []
    for t in raw:
        if not isinstance(t, dict) or len(t) != 1 or next(iter(t)) not in ("category", "text"):
            raise BadRequest('Each topic must be {"category": code} or {"text": words}.')
        kind = next(iter(t))
        value = take_text(dict(t), kind)
        if not value:
            raise BadRequest("A topic must not be empty.")
        topics.append((kind, value))
    return await on_thread(request.app.state, request.app.state.searcher.daily, date, topics)


@endpoint(cost=1)
async def visit(request):
    data = await read_json(request)
    kind = data.pop("kind", None)
    nothing_left(data)
    if kind not in KINDS:
        raise BadRequest("kind must be one of %s." % ", ".join(KINDS))
    request.app.state.visits.add(kind)
    return {"ok": True}


async def health(request):
    return JSONResponse({"ok": True, "papers": request.app.state.searcher.count})


async def not_found(request, exc):
    return error(exc.status_code, "not_found" if exc.status_code == 404 else "not_allowed",
                 "There is nothing at this address." if exc.status_code == 404 else "This address does not accept that.")


class Files:
    """The files in static/, read and compressed once at the start. When a link to the site is posted, everybody
    opens the page in the same minute; compressing it again for each visitor was most of that work."""
    TYPES = {".html": "text/html; charset=utf-8", ".css": "text/css; charset=utf-8", ".js": "text/javascript; charset=utf-8",
             ".json": "application/json", ".svg": "image/svg+xml"}

    def __init__(self, directory):
        self.files = {}
        for name in os.listdir(directory):
            with open(os.path.join(directory, name), "rb") as f:
                raw = f.read()
            headers = {"ETag": '"%s"' % hashlib.sha256(raw).hexdigest()[:20], "Vary": "Accept-Encoding",
                       "Content-Type": self.TYPES[os.path.splitext(name)[1]], "Cache-Control": "no-cache"}
            packed = dict(headers, **{"Content-Encoding": "gzip"})
            self.files["/" + name] = (Response(raw, headers=headers), Response(gzip.compress(raw, 9), headers=packed),
                                      Response(status_code=304, headers={k: headers[k] for k in ("ETag", "Cache-Control", "Vary")}))
        self.files["/"] = self.files["/index.html"]

    async def __call__(self, scope, receive, send):
        request = Request(scope)
        if request.method not in ("GET", "HEAD"):
            raise HTTPException(405)
        found = self.files.get(scope["path"])
        if found is None:
            raise HTTPException(404)
        plain, packed, same = found
        if plain.headers["etag"] in request.headers.get("if-none-match", ""):
            answer = same
        else:
            answer = packed if "gzip" in request.headers.get("accept-encoding", "") else plain
        await answer(scope, receive, send)


class SecurityHeaders:
    """The page loads only its own files, cannot be framed, and sends no address to other sites."""
    HEADERS = [(b"content-security-policy", b"default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' data:; "
                b"connect-src 'self'; manifest-src 'self'; base-uri 'none'; form-action 'self'; frame-ancestors 'none'"),
               (b"x-content-type-options", b"nosniff"), (b"referrer-policy", b"no-referrer"),
               (b"permissions-policy", b"camera=(), geolocation=(), microphone=()"),
               (b"cross-origin-opener-policy", b"same-origin")]

    def __init__(self, app):
        self.app = app

    async def __call__(self, scope, receive, send):
        async def with_headers(message):
            if message["type"] == "http.response.start":
                headers = message["headers"] = list(message.get("headers", ())) + self.HEADERS
                if not any(k.lower() == b"cache-control" for k, _ in headers):
                    headers.append((b"cache-control", b"no-cache"))  # keep a copy, ask if it changed
            await send(message)
        await self.app(scope, receive, with_headers if scope["type"] == "http" else send)


def make_app(data_dir, model_dir=embed.DEFAULT_DIR, state_dir=None, rate=None, burst=None):
    state_dir = state_dir or os.environ.get("VECDB_WEB_STATE") or os.path.join(HERE, "var", "state")

    @contextlib.asynccontextmanager
    async def lifespan(app):
        embedder = None
        if embed.available(model_dir):
            embedder = embed.Embedder(model_dir)
            embedder("warm up")
        else:
            log.warning("no embedding model in %s: free text is matched by words (python -m web.embed fetches it)", model_dir)
        s = app.state
        s.searcher = Searcher(data_dir, embedder)
        s.visits = Visits(os.path.join(state_dir, "visits.json"))
        s.limiter = RateLimiter(rate or env_int("VECDB_WEB_RATE", 300), burst or env_int("VECDB_WEB_BURST", 900))
        s.proxies = env_int("VECDB_WEB_PROXIES", 0)
        s.ip_header = os.environ.get("VECDB_WEB_IP_HEADER")
        threads = env_int("VECDB_WEB_THREADS", min(8, os.cpu_count() or 2))
        s.pool = anyio.CapacityLimiter(threads)
        s.waiting, s.max_waiting = 0, env_int("VECDB_WEB_QUEUE", 1024)

        async def save_visits():
            while True:
                await asyncio.sleep(20)
                try:
                    await anyio.to_thread.run_sync(s.visits.save)
                except OSError as e:
                    log.warning("visit counts not saved: %s", e)
        saver = asyncio.create_task(save_visits())
        log.info("ready: %d papers, free text by %s, %d threads", s.searcher.count,
                 "meaning" if embedder else "words", threads)
        try:
            yield
        finally:
            saver.cancel()
            with contextlib.suppress(OSError):
                s.visits.save()
            s.searcher.close()

    return Starlette(
        routes=[
            Route("/api/info", info), Route("/api/search", search, methods=["POST"]),
            Route("/api/compare", compare, methods=["POST"]), Route("/api/paper/{id:int}", paper),
            Route("/api/find/{arxiv_id:path}", find),
            Route("/api/daily", daily, methods=["POST"]), Route("/api/visit", visit, methods=["POST"]),
            Route("/healthz", health), Mount("/", Files(os.path.join(HERE, "static"))),
        ],
        middleware=[Middleware(SecurityHeaders), Middleware(GZipMiddleware, minimum_size=800, compresslevel=5)],
        exception_handlers={404: not_found, 405: not_found}, lifespan=lifespan)


# No access log: it would record addresses. Failures are still logged.
SERVER = {"http": Protocol, "access_log": False, "log_level": "warning", "timeout_keep_alive": 15, "backlog": 2048,
          "limit_concurrency": 8000, "server_header": False}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=env_int("PORT", 8000))
    ap.add_argument("--data", default=os.environ.get("VECDB_WEB_DATA") or os.path.join(HERE, "var", "sample"))
    a = ap.parse_args()
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
    if not os.path.exists(a.data):
        raise SystemExit("%s does not exist: build it with  python -m web.build --out %s" % (a.data, a.data))
    soft, hard = resource.getrlimit(resource.RLIMIT_NOFILE)  # one per open connection; 1024 is too few
    want = 65536 if hard == resource.RLIM_INFINITY else min(65536, hard)
    if soft < want:
        resource.setrlimit(resource.RLIMIT_NOFILE, (want, hard))
    try:  # opening it here once gives a plain message; the server then opens it for good
        Searcher(a.data).close()
    except VecDBError as e:
        if "locked by another process" in str(e):
            raise SystemExit("%s is in use: the site is probably already running. Stop that copy first." % a.data) from None
        raise SystemExit("cannot open %s: %s" % (a.data, e)) from None
    uvicorn.run(make_app(a.data), host=a.host, port=a.port, **SERVER)


if __name__ == "__main__":
    main()
