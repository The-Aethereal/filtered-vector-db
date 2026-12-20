# Python bindings (ctypes)

`include/vecdb/c_api.h` + `src/db/c_api.cc` expose a plain C API; `python/vecdb.py` wraps it with
`ctypes` only (numpy is optional: numpy arrays are accepted and converted to float32).

## Build and test

    cmake --build build/release --target vecdb_c      # produces build/release/libvecdb_c.so
    python3 python/test_vecdb.py                      # or VECDB_LIB=/path/libvecdb_c.so python3 ...

## Usage

    import sys; sys.path.insert(0, "python")
    import vecdb
    with vecdb.VecDB("/tmp/db", dim=128, attrs=["category"], metric="l2", sync="every_n") as db:
        db.insert(1, vec, {"category": 3})
        db.search(q, k=10, filter="category=3", strategy="auto")   # [(id, dist), ...]
        db.remove(1)
        db.checkpoint()

- metric: `l2`, `ip`, `cosine`. sync: `every_record`, `every_n`, `none`.
- strategy: `pre`, `post`, `strict`, `permissive`, `auto`.
- filter: `None`/`""` or `attr=value`. TODO: switch to `meta/filter_parse` for the full syntax.
- Errors raise `VecDBError` carrying the message from `vecdb_last_error()` (per thread).
- C API: see `include/vecdb/c_api.h`; functions return NULL / -1 / nonzero on error.
