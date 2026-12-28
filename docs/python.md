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
        db.search(q, k=10, filter="category IN [3, 4]", strategy="auto")   # [(id, dist), ...]
        db.remove(1)
        db.checkpoint()

- To open an existing database, give only its path: `vecdb.VecDB("/tmp/db")`. `db.dim`, `db.attrs`, `db.metric` and
  `db.settings` then hold the values it was created with. If you do pass `dim`, the metric and attributes must match.
- metric: `l2`, `ip`, `cosine`. sync: `every_record`, `every_n`, `none`.
- strategy: `pre`, `post`, `strict`, `permissive`, `auto`.
- `ef`: how many candidates a graph search keeps (default `max(k, 100)`); more is slower and more accurate.
- `db.search_with_stats(...)` returns `(hits, stats)`: the strategy that ran, distances computed, how many vectors pass
  the filter, time in ms. `db.stats()` gives live and deleted counts, `db.get_vector(id)` a stored vector.
- `db.insert_many(ids, vecs, attrs)` shares one fsync between all of them (100 or more at a time is a good size). A bad item
  inserts nothing; a crash in the middle may leave the first items without the rest.
- `db.compact()` removes deleted vectors from the index; `db.checkpoint()` makes the next open fast. Searches in other threads go on
  during both. A checkpoint starts by itself after 10,000 writes: `VecDB(..., checkpoint_every=0)` turns that off,
  `compact_at=0.3` also compacts when 30 % of the index is deleted. `M` and `ef_construction` set the index at creation.
- filter: `None`/`""` or an expression with `=`, `!=`, `<`, `<=`, `>`, `>=`, `IN [..]`, `BETWEEN .. AND ..`, `AND`, `OR`, `NOT` and parentheses,
  e.g. `"year BETWEEN 2020 AND 2023 AND NOT category IN [1, 2]"` (the same language as the CLI).
- attributes: a dict in any order; values are integers in 0..4294967295, anything else raises `VecDBError`.
- vectors with NaN, infinite or extremely large components (squared length above the float range) are refused.
- Errors raise `VecDBError` carrying the message from `vecdb_last_error()` (per thread).
- C API: see `include/vecdb/c_api.h`; functions return NULL / -1 / nonzero on error.
