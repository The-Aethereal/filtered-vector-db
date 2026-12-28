"""ctypes wrapper for the vecdb C API (stdlib only; numpy optional).

Build first (cmake --build build/release --target vecdb_c), then either set VECDB_LIB to the
path of libvecdb_c.so or let this module search build/*/libvecdb_c.so next to the repo.
"""
import ctypes
import glob
import operator
import os

L2, INNER_PRODUCT, COSINE = 0, 1, 2
SYNC_EVERY_RECORD, SYNC_EVERY_N, SYNC_NONE = 0, 1, 2
PRE, POST, STRICT, PERMISSIVE, AUTO = 0, 1, 2, 3, 4

_STRATEGIES = {"pre": PRE, "post": POST, "strict": STRICT, "permissive": PERMISSIVE, "auto": AUTO}
_STRATEGY_NAMES = {v: k for k, v in _STRATEGIES.items()}
_METRICS = {"l2": L2, "ip": INNER_PRODUCT, "cosine": COSINE}
_SYNCS = {"every_record": SYNC_EVERY_RECORD, "every_n": SYNC_EVERY_N, "none": SYNC_NONE}


class VecDBError(Exception):
    pass


def _find_lib():
    env = os.environ.get("VECDB_LIB")
    if env:
        return env
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    for pat in ("build/release/libvecdb_c.so", "build/*/libvecdb_c.so", "build/libvecdb_c.so"):
        hits = sorted(glob.glob(os.path.join(root, pat)))
        if hits:
            return hits[0]
    raise VecDBError("libvecdb_c.so not found; build target vecdb_c or set VECDB_LIB")


_lib = None


class _Options(ctypes.Structure):
    _fields_ = [("dim", ctypes.c_uint32), ("n_attrs", ctypes.c_uint32), ("attr_names", ctypes.POINTER(ctypes.c_char_p)),
                ("metric", ctypes.c_int), ("sync", ctypes.c_int), ("m", ctypes.c_uint32),
                ("ef_construction", ctypes.c_uint32), ("checkpoint_every", ctypes.c_uint64), ("compact_at", ctypes.c_double)]


class _Settings(ctypes.Structure):
    _fields_ = [("dim", ctypes.c_uint32), ("metric", ctypes.c_int), ("n_attrs", ctypes.c_uint32),
                ("m", ctypes.c_uint32), ("m0", ctypes.c_uint32), ("ef_construction", ctypes.c_uint32),
                ("normalized", ctypes.c_int)]


class _SearchStats(ctypes.Structure):
    _fields_ = [("strategy", ctypes.c_int), ("fallback", ctypes.c_int), ("dist_comps", ctypes.c_uint64),
                ("hops", ctypes.c_uint64), ("visited", ctypes.c_uint64), ("passing", ctypes.c_uint64),
                ("ms", ctypes.c_double)]


class _Stats(ctypes.Structure):
    _fields_ = [("live", ctypes.c_uint64), ("deleted", ctypes.c_uint64), ("log_records", ctypes.c_uint64),
                ("maintenance_ok", ctypes.c_int)]


def _load():
    global _lib
    if _lib is not None:
        return _lib
    lib = ctypes.CDLL(_find_lib())
    c_p = ctypes.c_void_p
    lib.vecdb_options_init.restype = None
    lib.vecdb_options_init.argtypes = [ctypes.POINTER(_Options)]
    lib.vecdb_open_with.restype = c_p
    lib.vecdb_open_with.argtypes = [ctypes.c_char_p, ctypes.POINTER(_Options)]
    lib.vecdb_insert_batch.restype = ctypes.c_int
    lib.vecdb_insert_batch.argtypes = [c_p, ctypes.c_uint32] + [ctypes.c_void_p] * 5
    lib.vecdb_compact.restype = ctypes.c_int
    lib.vecdb_compact.argtypes = [c_p]
    lib.vecdb_get_settings.restype = ctypes.c_int
    lib.vecdb_get_settings.argtypes = [c_p, ctypes.POINTER(_Settings)]
    lib.vecdb_attr_name.restype = ctypes.c_char_p
    lib.vecdb_attr_name.argtypes = [c_p, ctypes.c_uint32]
    lib.vecdb_insert.restype = ctypes.c_int
    lib.vecdb_insert.argtypes = [c_p, ctypes.c_uint64, ctypes.c_void_p, ctypes.c_uint32,
                                 ctypes.c_void_p, ctypes.c_void_p]
    lib.vecdb_remove.restype = ctypes.c_int
    lib.vecdb_remove.argtypes = [c_p, ctypes.c_uint64]
    lib.vecdb_search.restype = ctypes.c_int
    lib.vecdb_search.argtypes = [c_p, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_char_p,
                                 ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p]
    lib.vecdb_search_ex.restype = ctypes.c_int
    lib.vecdb_search_ex.argtypes = [c_p, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_char_p, ctypes.c_int,
                                    ctypes.c_uint32, ctypes.c_void_p, ctypes.c_void_p,
                                    ctypes.POINTER(_SearchStats)]
    lib.vecdb_get_vector.restype = ctypes.c_int
    lib.vecdb_get_vector.argtypes = [c_p, ctypes.c_uint64, ctypes.c_void_p]
    lib.vecdb_get_stats.restype = ctypes.c_int
    lib.vecdb_get_stats.argtypes = [c_p, ctypes.POINTER(_Stats)]
    lib.vecdb_checkpoint.restype = ctypes.c_int
    lib.vecdb_checkpoint.argtypes = [c_p]
    lib.vecdb_close.restype = None
    lib.vecdb_close.argtypes = [c_p]
    lib.vecdb_last_error.restype = ctypes.c_char_p
    lib.vecdb_last_error.argtypes = []
    _lib = lib
    return lib


def _err(what):
    return VecDBError("%s: %s" % (what, _load().vecdb_last_error().decode("utf-8", "replace")))


def _uint(value, bits, what):
    """value as an int in 0..2**bits-1. ctypes would wrap -1 or 2**bits silently."""
    try:
        v = operator.index(value)  # int, bool, numpy integers; not float or str
    except TypeError:
        raise VecDBError("%s must be an integer, got %r" % (what, value)) from None
    if not 0 <= v < 1 << bits:
        raise VecDBError("%s must be in 0..%d, got %d" % (what, (1 << bits) - 1, v))
    return v


def _text(value, what):
    """value as UTF-8. C strings end at the first NUL, so a NUL would silently cut the text short."""
    if not isinstance(value, str):
        raise VecDBError("%s must be a string, got %r" % (what, value))
    try:
        b = value.encode()
    except UnicodeEncodeError:
        raise VecDBError("%s is not valid Unicode: %r" % (what, value)) from None
    if b"\0" in b:
        raise VecDBError("%s must not contain a NUL character" % what)
    return b


def _choice(value, names, what):
    """A name from `names`, or one of their numbers (as in the C API)."""
    v = names.get(value) if isinstance(value, str) else value
    if type(v) is not int or v not in names.values():
        raise VecDBError("%s must be one of %s, got %r" % (what, ", ".join(names), value))
    return v


def _float_buf(vec, dim):
    """Returns (buffer object kept alive, pointer). Accepts numpy arrays or float sequences."""
    try:  # numpy fast path, only if the caller already uses numpy
        import numpy as np
        if isinstance(vec, np.ndarray):
            arr = np.ascontiguousarray(vec, dtype=np.float32)
            if arr.shape != (dim,):
                raise VecDBError("vector must have shape (%d,)" % dim)
            return arr, arr.ctypes.data
    except ImportError:
        pass
    if len(vec) != dim:
        raise VecDBError("vector must have length %d" % dim)
    buf = (ctypes.c_float * dim)(*vec)
    return buf, ctypes.addressof(buf)


def _matrix_buf(vecs, n, dim):
    """Like _float_buf for n vectors, one after the other."""
    try:
        import numpy as np
        if isinstance(vecs, np.ndarray):
            arr = np.ascontiguousarray(vecs, dtype=np.float32)
            if arr.shape != (n, dim):
                raise VecDBError("vectors must have shape (%d, %d), got %s" % (n, dim, arr.shape))
            return arr, arr.ctypes.data
    except ImportError:
        pass
    buf = (ctypes.c_float * max(1, n * dim))()
    for i, v in enumerate(vecs):
        if len(v) != dim:
            raise VecDBError("vector %d has length %d, not %d" % (i, len(v), dim))
        buf[i * dim:(i + 1) * dim] = v
    return buf, ctypes.addressof(buf)


class VecDB:
    """VecDB(path) opens an existing database with the settings it was created with.

    VecDB(path, dim, attrs, metric) creates one, or opens one that has exactly these settings.
    After opening, .dim, .attrs, .metric and .settings hold the stored values."""

    _h = None

    def __init__(self, path, dim=None, attrs=(), metric="l2", sync="every_record", *, M=None, ef_construction=None,
                 checkpoint_every=None, compact_at=None):
        """M, ef_construction: index settings, used when the database is created (default 16, 200).
        checkpoint_every: write a snapshot after this many writes, 0 = never (default 10000).
        compact_at: rebuild the index when this share of it is deleted, 0 = never (default 0)."""
        lib = _load()
        o = _Options()
        lib.vecdb_options_init(ctypes.byref(o))
        o.sync = _choice(sync, _SYNCS, "sync")
        if dim is None:
            if attrs or metric != "l2" or M is not None or ef_construction is not None:
                raise VecDBError("attrs, metric, M and ef_construction need dim; to open an existing database, give only its path")
        else:
            if isinstance(attrs, (str, bytes)):
                raise VecDBError("attrs must be a list of names, got %r" % (attrs,))
            attrs = [_text(a, "attribute name") for a in attrs]
            o.dim = _uint(dim, 32, "dim")
            if o.dim == 0:
                raise VecDBError("dim must be at least 1")
            o.n_attrs = len(attrs)
            o.attr_names = (ctypes.c_char_p * max(1, len(attrs)))(*attrs)
            o.metric = _choice(metric, _METRICS, "metric")
        if M is not None:
            o.m = _uint(M, 32, "M")
        if ef_construction is not None:
            o.ef_construction = _uint(ef_construction, 32, "ef_construction")
        if checkpoint_every is not None:
            o.checkpoint_every = _uint(checkpoint_every, 64, "checkpoint_every")
        if compact_at is not None:
            o.compact_at = float(compact_at)
        self._h = lib.vecdb_open_with(os.fsencode(path), ctypes.byref(o))
        if not self._h:
            raise _err("open")
        st = _Settings()
        lib.vecdb_get_settings(self._h, ctypes.byref(st))
        self.dim = st.dim
        self.attrs = [lib.vecdb_attr_name(self._h, i).decode() for i in range(st.n_attrs)]
        self.metric = {v: k for k, v in _METRICS.items()}[st.metric]
        self.settings = {"dim": st.dim, "metric": self.metric, "attrs": list(self.attrs), "M": st.m,
                         "M0": st.m0, "ef_construction": st.ef_construction,
                         "normalized": bool(st.normalized)}

    def _pairs(self, attrs):
        """[(attribute id, value)] in the ascending order the engine wants."""
        if attrs is None:
            return []
        if not hasattr(attrs, "items"):
            raise VecDBError("attrs must be a dict of attribute name -> value, got %r" % (attrs,))
        pairs = []
        for k, v in attrs.items():
            if isinstance(k, str):
                if k not in self.attrs:
                    raise VecDBError("unknown attribute %r (have: %s)" % (k, ", ".join(self.attrs)))
                k = self.attrs.index(k)
            pairs.append((_uint(k, 16, "attribute index"), _uint(v, 32, "attribute value")))
        return sorted(pairs)

    def insert_many(self, ids, vecs, attrs=None):
        """Inserts many vectors with one fsync instead of one each; much faster with sync="every_record".

        vecs: a 2-d numpy array or a list of vectors. attrs: a list with one dict (or None) per vector.
        If an item is invalid or its id exists, nothing is inserted and the error names the item. When it returns,
        everything is as durable as after insert(). It is not atomic: after a crash in the middle, the first items
        may exist without the rest."""
        ids = [_uint(i, 64, "id") for i in ids]
        n = len(ids)
        if len(vecs) != n or (attrs is not None and len(attrs) != n):
            raise VecDBError("ids, vecs and attrs must have the same length")
        flat = _matrix_buf(vecs, n, self.dim)
        pairs = [self._pairs(a) for a in attrs] if attrs is not None else []
        every = [p for item in pairs for p in item]
        counts = (ctypes.c_uint32 * max(1, n))(*[len(p) for p in pairs])
        rc = _load().vecdb_insert_batch(
            self._handle(), n, (ctypes.c_uint64 * max(1, n))(*ids), flat[1], counts,
            (ctypes.c_uint16 * max(1, len(every)))(*[p[0] for p in every]),
            (ctypes.c_uint32 * max(1, len(every)))(*[p[1] for p in every]))
        if rc != 0:
            raise _err("insert_many")

    def insert(self, id, vec, attrs=None):
        """attrs: dict attr-name-or-index -> uint32 value, in any order."""
        id = _uint(id, 64, "id")
        pairs = self._pairs(attrs)
        n = len(pairs)
        ids_b = (ctypes.c_uint16 * max(1, n))(*[p[0] for p in pairs])
        vals_b = (ctypes.c_uint32 * max(1, n))(*[p[1] for p in pairs])
        keep, ptr = _float_buf(vec, self.dim)
        rc = _load().vecdb_insert(self._handle(), id, ptr, n, ctypes.addressof(ids_b),
                                  ctypes.addressof(vals_b))
        del keep
        if rc != 0:
            raise _err("insert")

    def remove(self, id):
        if _load().vecdb_remove(self._handle(), _uint(id, 64, "id")) != 0:
            raise _err("remove")

    def search(self, q, k=10, filter=None, strategy="auto", ef=0):
        """Returns [(id, distance), ...] nearest first.

        filter: None, or e.g. "year BETWEEN 2020 AND 2023 AND NOT category IN [1, 2]".
        ef: candidates a graph search keeps; 0 = max(k, 100), more is slower and more accurate."""
        return self.search_with_stats(q, k, filter, strategy, ef)[0]

    def search_with_stats(self, q, k=10, filter=None, strategy="auto", ef=0):
        """search(), plus a dict of what it did: strategy (the one that ran, None if no vector passes the
        filter), fallback, dist_comps, hops, visited, passing, ms."""
        k = min(_uint(k, 31, "k"), self.stats()["live"])  # sizes the buffers: never more than there is
        st = _choice(strategy, _STRATEGIES, "strategy")
        ids = (ctypes.c_uint64 * max(1, k))()
        dists = (ctypes.c_float * max(1, k))()
        keep, ptr = _float_buf(q, self.dim)
        f = None if filter is None else _text(filter, "filter")
        out = _SearchStats()
        n = _load().vecdb_search_ex(self._handle(), ptr, k, f, st, _uint(ef, 32, "ef"),
                                    ctypes.addressof(ids), ctypes.addressof(dists), ctypes.byref(out))
        del keep
        if n < 0:
            raise _err("search")
        stats = {name: getattr(out, name) for name, _ in _SearchStats._fields_}
        stats["fallback"] = bool(out.fallback)
        stats["strategy"] = _STRATEGY_NAMES[out.strategy] if out.strategy != AUTO else None
        return [(ids[i], dists[i]) for i in range(n)], stats

    def get_vector(self, id):
        """The stored vector of an id, as a list of floats. Raises VecDBError if there is none."""
        buf = (ctypes.c_float * self.dim)()
        if _load().vecdb_get_vector(self._handle(), _uint(id, 64, "id"), ctypes.addressof(buf)) != 0:
            raise _err("get_vector")
        return list(buf)

    def stats(self):
        """live: vectors that can be found. deleted: removed ones still in the index until compact().
        log_records: writes since the last checkpoint, replayed by the next open. maintenance_ok: False if the last
        automatic checkpoint or compaction failed, for example on a full disk."""
        out = _Stats()
        if _load().vecdb_get_stats(self._handle(), ctypes.byref(out)) != 0:
            raise _err("stats")
        return {"live": out.live, "deleted": out.deleted, "log_records": out.log_records,
                "maintenance_ok": bool(out.maintenance_ok)}

    def _handle(self):
        if not self._h:
            raise VecDBError("the database is closed")
        return self._h

    def compact(self):
        """Rebuilds the index without deleted vectors. Searches in other threads go on; writes wait."""
        if _load().vecdb_compact(self._handle()) != 0:
            raise _err("compact")

    def checkpoint(self):
        """Writes a snapshot, so that the next open is fast. Searches in other threads go on; writes wait."""
        if _load().vecdb_checkpoint(self._handle()) != 0:
            raise _err("checkpoint")

    def close(self):
        if self._h:
            _load().vecdb_close(self._h)
            self._h = None

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()

    def __del__(self):
        try:
            self.close()
        except Exception:
            pass
