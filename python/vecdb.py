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


class _Settings(ctypes.Structure):
    _fields_ = [("dim", ctypes.c_uint32), ("metric", ctypes.c_int), ("n_attrs", ctypes.c_uint32),
                ("m", ctypes.c_uint32), ("m0", ctypes.c_uint32), ("ef_construction", ctypes.c_uint32),
                ("normalized", ctypes.c_int)]


def _load():
    global _lib
    if _lib is not None:
        return _lib
    lib = ctypes.CDLL(_find_lib())
    c_p = ctypes.c_void_p
    lib.vecdb_open.restype = c_p
    lib.vecdb_open.argtypes = [ctypes.c_char_p, ctypes.c_uint32, ctypes.c_uint32,
                               ctypes.POINTER(ctypes.c_char_p), ctypes.c_int, ctypes.c_int]
    lib.vecdb_open_existing.restype = c_p
    lib.vecdb_open_existing.argtypes = [ctypes.c_char_p, ctypes.c_int]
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


def _choice(value, names, what):
    """A name from `names`, or one of their numbers (as in the C API)."""
    v = names.get(value) if isinstance(value, str) else value
    if v not in names.values():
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


class VecDB:
    """VecDB(path) opens an existing database with the settings it was created with.

    VecDB(path, dim, attrs, metric) creates one, or opens one that has exactly these settings.
    After opening, .dim, .attrs, .metric and .settings hold the stored values."""

    _h = None

    def __init__(self, path, dim=None, attrs=(), metric="l2", sync="every_record"):
        lib = _load()
        s = _choice(sync, _SYNCS, "sync")
        if dim is None:
            if list(attrs) or metric != "l2":
                raise VecDBError("attrs and metric need dim; to open an existing database, give only its path")
            self._h = lib.vecdb_open_existing(os.fsencode(path), s)
        else:
            attrs = list(attrs)
            names = (ctypes.c_char_p * max(1, len(attrs)))(*[a.encode() for a in attrs])
            self._h = lib.vecdb_open(os.fsencode(path), _uint(dim, 32, "dim"), len(attrs), names,
                                     _choice(metric, _METRICS, "metric"), s)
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

    def insert(self, id, vec, attrs=None):
        """attrs: dict attr-name-or-index -> uint32 value, in any order."""
        id = _uint(id, 64, "id")
        pairs = []
        for k, v in (attrs or {}).items():
            if isinstance(k, str):
                if k not in self.attrs:
                    raise VecDBError("unknown attribute %r (have: %s)" % (k, ", ".join(self.attrs)))
                k = self.attrs.index(k)
            pairs.append((_uint(k, 16, "attribute index"), _uint(v, 32, "attribute value")))
        pairs.sort()  # the engine wants ascending attribute ids
        ids, vals = [p[0] for p in pairs], [p[1] for p in pairs]
        n = len(ids)
        ids_b = (ctypes.c_uint16 * max(1, n))(*ids)
        vals_b = (ctypes.c_uint32 * max(1, n))(*vals)
        keep, ptr = _float_buf(vec, self.dim)
        rc = _load().vecdb_insert(self._h, id, ptr, n, ctypes.addressof(ids_b),
                                  ctypes.addressof(vals_b))
        del keep
        if rc != 0:
            raise _err("insert")

    def remove(self, id):
        if _load().vecdb_remove(self._h, _uint(id, 64, "id")) != 0:
            raise _err("remove")

    def search(self, q, k=10, filter=None, strategy="auto"):
        """Returns [(id, distance), ...] nearest first.

        filter: None, or e.g. "year BETWEEN 2020 AND 2023 AND NOT category IN [1, 2]"."""
        k = _uint(k, 31, "k")
        st = _choice(strategy, _STRATEGIES, "strategy")
        ids = (ctypes.c_uint64 * max(1, k))()
        dists = (ctypes.c_float * max(1, k))()
        keep, ptr = _float_buf(q, self.dim)
        f = filter.encode() if filter else None
        n = _load().vecdb_search(self._h, ptr, k, f, st, ctypes.addressof(ids),
                                 ctypes.addressof(dists))
        del keep
        if n < 0:
            raise _err("search")
        return [(ids[i], dists[i]) for i in range(n)]

    def checkpoint(self):
        if _load().vecdb_checkpoint(self._h) != 0:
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
