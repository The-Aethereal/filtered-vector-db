"""Tiny helpers for the TEXMEX .fvecs / .ivecs format (see docs/data.md)."""
import os
import numpy as np

KNOWN = {
    "sift10k": 10_000, "sift100k": 100_000, "sift1m": 1_000_000,
    "gist100k": 100_000, "gist1m": 1_000_000,
}
# raw-file family: (subdir of data/, base file, query file, official groundtruth file)
FAMILY = {
    "sift": ("sift", "sift_base.fvecs", "sift_query.fvecs", "sift_groundtruth.ivecs"),
    "gist": ("gist", "gist_base.fvecs", "gist_query.fvecs", "gist_groundtruth.ivecs"),
}


def parse_dataset(name):
    """Return (N, derived_dir_name). 'custom:<N>' means the first N base vectors."""
    if name in KNOWN:
        return KNOWN[name], name
    if name.startswith("custom:"):
        n = int(name.split(":", 1)[1])
        return n, f"custom{n}"
    raise ValueError(f"unknown dataset {name!r}")


def raw_paths(data_dir, name):
    """Return (base, query, groundtruth) paths of the raw files for a dataset name."""
    fam = "gist" if name.startswith("gist") else "sift"  # custom:<N> uses SIFT
    sub, b, q, g = FAMILY[fam]
    return tuple(os.path.join(data_dir, sub, f) for f in (b, q, g))


def derived_dir(data_dir, name):
    return os.path.join(data_dir, "derived", parse_dataset(name)[1])


def _read(path, dtype, n):
    dim = int(np.fromfile(path, dtype="<i4", count=1)[0])
    raw = np.memmap(path, dtype="<i4", mode="r")
    if raw.size % (dim + 1) != 0:
        raise ValueError(f"{path}: size is not a multiple of dim+1")
    rows = raw.reshape(-1, dim + 1)
    if n is not None:
        rows = rows[:n]
    if not np.all(rows[:, 0] == dim):
        raise ValueError(f"{path}: records have different dims")
    body = np.ascontiguousarray(rows[:, 1:])  # copy out of the memmap
    return body.view(dtype)


def read_fvecs(path, n=None):
    """Read the first n vectors (all if n is None) as an (n, d) float32 array."""
    return _read(path, np.dtype("<f4"), n)


def read_ivecs(path, n=None):
    """Read the first n rows (all if n is None) as an (n, d) int32 array."""
    return _read(path, np.dtype("<i4"), n)


def _write(path, arr, dtype):
    arr = np.asarray(arr)
    if arr.ndim != 2:
        raise ValueError("expected a 2-D array")
    arr = np.ascontiguousarray(arr, dtype=dtype)
    n, d = arr.shape
    out = np.empty((n, d + 1), dtype="<i4")
    out[:, 0] = d
    out[:, 1:] = arr.view("<i4")
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    tmp = path + ".tmp"  # write-then-rename: a killed run never leaves a truncated file
    out.tofile(tmp)
    os.replace(tmp, path)


def write_fvecs(path, arr):
    _write(path, arr, np.dtype("<f4"))


def write_ivecs(path, arr):
    _write(path, arr, np.dtype("<i4"))
