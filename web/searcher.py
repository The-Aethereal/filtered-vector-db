"""What the site can answer: search, comparison of the strategies, one paper, and the daily set.

Reads a directory made by web/build.py. Everything here only reads; methods may be called from
several threads at once."""
import datetime
import functools
import hashlib
import os
import re
import sqlite3
import sys
import threading

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "python"))
import vecdb  # noqa: E402
from vecdb import VecDBError  # noqa: E402,F401  (app.py reports it)

from .topics import NAMES  # noqa: E402

STRATEGIES = ("pre", "post", "strict", "permissive")
FIRST_YEAR, LAST_YEAR = 1900, 2100


class BadRequest(Exception):
    """The visitor can fix this; the message says how."""


class Searcher:
    def __init__(self, data_dir, embedder=None):
        self._db = vecdb.VecDB(os.path.join(data_dir, "db"), sync="none")  # settings come from the directory
        self._path = os.path.join(data_dir, "papers.sqlite")
        self._local = threading.local()
        self.embedder = embedder
        self.codes = dict(self._sql("SELECT id, code FROM categories"))
        self._ids = {code: i for i, code in self.codes.items()}
        counts = dict(self._sql("SELECT category, count(*) FROM papers GROUP BY category"))
        self.count = sum(counts.values())
        first, last = self._sql("SELECT min(year), max(year) FROM papers")[0]
        self.info = {
            "papers": self.count, "first_year": first, "last_year": last,
            "categories": sorted(({"code": c, "name": NAMES.get(c, c), "papers": counts.get(i, 0)}
                                  for i, c in self.codes.items()), key=lambda c: -c["papers"]),
            "understands_text": embedder is not None,
        }
        self._embed_cached = functools.lru_cache(4096)(embedder) if embedder else None
        self._pool = functools.lru_cache(1024)(self._make_pool)

    def close(self):
        self._db.close()

    def _sql(self, query, args=()):
        con = getattr(self._local, "con", None)
        if con is None:  # SQLite connections stay on the thread that opened them
            con = self._local.con = sqlite3.connect("file:%s?mode=ro&immutable=1" % self._path, uri=True)
        return con.execute(query, args).fetchall()

    def papers(self, ids):
        marks = ",".join("?" * len(ids))
        rows = {r[0]: r for r in self._sql(
            "SELECT id, arxiv_id, title, abstract, category, year, month FROM papers WHERE id IN (%s)" % marks, ids)}
        return [{"id": i, "arxiv_id": rows[i][1], "title": rows[i][2], "abstract": rows[i][3],
                 "category": self.codes[rows[i][4]], "topic": NAMES.get(self.codes[rows[i][4]], self.codes[rows[i][4]]),
                 "year": rows[i][5], "month": rows[i][6]} for i in ids if i in rows]

    def find(self, arxiv_id):
        rows = self._sql("SELECT id FROM papers WHERE arxiv_id=?", (arxiv_id[:40],))
        return rows[0][0] if rows else None

    def _exact(self, text, n, categories=(), year_from=None, year_to=None):
        """Papers that the text names: its arXiv number, or every word of it in the title or abstract, best first.
        A search by meaning alone does not know names, acronyms and numbers."""
        number = re.search(r"(?<![\w.])(\d{4}\.\d{4,5}|[a-z-]+(?:\.[A-Z]{2})?/\d{7})(?:v\d+)?(?![\w.])", text)
        if number:
            i = self.find(number.group(1))
            return [i] if i is not None else []
        words = re.findall(r"\w+", text.lower())
        if not words or len(words) > 40:
            return []
        where, args = "", []
        if categories:
            where += " AND p.category IN (%s)" % ",".join("?" * len(categories))
            args += [self._ids[c] for c in categories]
        if year_from is not None:
            where, args = where + " AND p.year >= ?", args + [year_from]
        if year_to is not None:
            where, args = where + " AND p.year <= ?", args + [year_to]
        return [r[0] for r in self._sql(
            "SELECT p.id FROM words JOIN papers p ON p.id = words.rowid WHERE words MATCH ?" + where +
            " ORDER BY bm25(words, 4.0, 1.0) LIMIT ?", [" ".join('"%s"' % w for w in words)] + args + [n])]

    def _by_words(self, text):
        """Without the model: the average vector of the papers that share the most telling words."""
        words = re.findall(r"\w+", text.lower())[:16]
        if not words:
            return None
        match = " OR ".join('"%s"' % w for w in words)
        rows = self._sql("SELECT rowid FROM words WHERE words MATCH ? ORDER BY bm25(words, 4.0, 1.0) LIMIT 3", (match,))
        if not rows:
            return None
        v = np.mean([self._unit(self._db.get_vector(r[0])) for r in rows], axis=0)
        return v.astype(np.float32)

    @staticmethod
    def _unit(v):
        v = np.asarray(v, dtype=np.float32)
        return v / max(float(np.linalg.norm(v)), 1e-12)

    def query_vector(self, text=None, like=None):
        """(vector, how it was made); vector is None if no word of the text is known."""
        if like is not None:
            try:
                return self._unit(self._db.get_vector(like)), "paper"
            except vecdb.VecDBError:
                raise BadRequest("There is no paper with number %d here." % like) from None
        if self._embed_cached:
            return self._embed_cached(" ".join(text.split())), "meaning"
        return self._by_words(text), "words"

    def filter_text(self, categories=(), year_from=None, year_to=None):
        """The filter in the engine's own language, from checked values only."""
        parts = []
        if categories:
            unknown = [c for c in categories if c not in self._ids]
            if unknown:
                raise BadRequest("Unknown topic: %s." % unknown[0][:40])
            parts.append("category IN [%s]" % ", ".join(str(self._ids[c]) for c in dict.fromkeys(categories)))
        if year_from is not None or year_to is not None:
            lo = FIRST_YEAR if year_from is None else year_from
            hi = LAST_YEAR if year_to is None else year_to
            if lo > hi:
                raise BadRequest("The first year (%d) is after the last year (%d)." % (lo, hi))
            parts.append("year BETWEEN %d AND %d" % (lo, hi))
        return " AND ".join(parts)

    def search(self, k=10, strategy="auto", text=None, like=None, **filters):
        where = self.filter_text(**filters)
        named = self._exact(text, k, **filters) if text is not None else []
        q, how = self.query_vector(text, like)
        if q is None and named:  # no model, and no word of an abstract: an arXiv number
            q = self._unit(self._db.get_vector(named[0]))
        if q is None:
            return {"results": [], "how": how, "filter": where, "stats": None}
        hits, stats = self._db.search_with_stats(q, k + (like is not None), where, strategy)
        close = {i: 1 - d for i, d in hits if i != like}
        ids = list(close)[:k]
        if named:
            # Two rankings, one list: a paper scores 1 / (60 + its place) in each (reciprocal rank fusion).
            score = {}
            for ranking in (named, ids):
                for place, i in enumerate(ranking):
                    score[i] = score.get(i, 0) + 1 / (60 + place)
            ids = sorted(score, key=lambda i: -score[i])[:k]
        results = self.papers(ids)
        for r in results:
            if r["id"] not in close:  # found by its words only
                close[r["id"]] = float(np.dot(self._unit(self._db.get_vector(r["id"])), self._unit(q)))
            r["similarity"] = round(close[r["id"]], 4)
            r["exact"] = r["id"] in named
        return {"results": results, "how": how, "filter": where, "stats": self._public(stats)}

    def _public(self, stats):
        return {"strategy": stats["strategy"], "fell_back": stats["fallback"], "ms": round(stats["ms"], 3),
                "distances": stats["dist_comps"], "passing": stats["passing"], "total": self.count}

    def compare(self, k=10, text=None, like=None, **filters):
        """The same question answered by the planner and by every fixed strategy. Each runs twice and the
        faster run counts, so that a cold cache does not decide the comparison."""
        where = self.filter_text(**filters)
        q, how = self.query_vector(text, like)
        if q is None:
            return {"how": how, "filter": where, "runs": []}
        # The scan goes first: it pushes everything else out of the processor's cache. Then one search that
        # is not counted, so that whichever graph search comes next is not the one that pays for that.
        runs = dict.fromkeys(("auto",) + STRATEGIES)
        for name in STRATEGIES + ("auto",):
            if name == "post":
                self._db.search_with_stats(q, k, where, "auto")
            a, b = (self._db.search_with_stats(q, k, where, name) for _ in range(2))
            hits, stats = min(a, b, key=lambda r: r[1]["ms"])
            runs[name] = ([i for i, _ in hits], self._public(stats))
        exact = set(runs["pre"][0])  # a scan of everything that passes cannot miss
        out = []
        for name, (ids, stats) in runs.items():
            out.append(dict(stats, asked=name, found=len(exact.intersection(ids)), of=len(exact)))
        return {"how": how, "filter": where, "runs": out}

    # ---- the daily set ----
    def _make_pool(self, kind, value):
        """The papers a topic draws from, in a fixed shuffled order."""
        if kind == "category":
            ids = [r[0] for r in self._sql("SELECT id FROM papers WHERE category=?", (self._ids[value],))]
        else:
            q, _ = self.query_vector(text=value)
            ids = [i for i, _ in self._db.search(q, 60)] if q is not None else []
        salt = (kind + ":" + value).encode()
        return sorted(ids, key=lambda i: hashlib.blake2b(b"%d" % i, key=hashlib.sha256(salt).digest()).digest())

    def daily(self, date, topics, n=5):
        """n papers for a date. A topic does not repeat a paper until it has shown all of its pool."""
        day = date.toordinal()
        pools = []
        for t in topics:
            if t[0] == "category" and t[1] not in self._ids:
                raise BadRequest("Unknown topic: %s." % t[1][:40])
            pools.append((t, self._pool(*t)))
        pools = [p for p in pools if p[1]]
        chosen, why = [], {}
        for step in range(n * max(1, len(pools))):
            if not pools or len(chosen) == n:
                break
            topic, pool = pools[step % len(pools)]
            i = pool[(day * n + step // len(pools)) % len(pool)]
            if i not in why:
                why[i] = topic[1]
                chosen.append(i)
        papers = self.papers(chosen)
        for p in papers:
            p["because"] = why[p["id"]]
        return {"date": str(date), "papers": papers}


def check_date(text, today=None):
    """A visitor's local date can differ from ours by a day; further ahead there is nothing to show yet."""
    try:
        date = datetime.date.fromisoformat(text)
    except (TypeError, ValueError):
        raise BadRequest("The date must look like 2026-12-28.") from None
    today = today or datetime.datetime.now(datetime.timezone.utc).date()
    if abs((date - today).days) > 1:
        raise BadRequest("The daily set is only available for today.")
    return date
