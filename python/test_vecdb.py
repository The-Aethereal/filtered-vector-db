"""Run after building target vecdb_c:  python3 python/test_vecdb.py  (or python3 -m unittest)."""
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vecdb  # noqa: E402

DIM = 4


def vec(i):
    return [float(i), 0.0, 0.0, 0.0]


class VecDBTest(unittest.TestCase):
    def test_insert_search_reopen(self):
        with tempfile.TemporaryDirectory() as d:
            with vecdb.VecDB(d, DIM, ["parity"], sync="none") as db:
                for i in range(50):
                    db.insert(i, vec(i), {"parity": i % 2})
                hits = db.search(vec(10) , 3)
                self.assertEqual(hits[0][0], 10)
                hits = db.search([10.2, 0, 0, 0], 3, filter="parity=1", strategy="pre")
                self.assertEqual(hits[0][0], 11)
                self.assertTrue(all(h[0] % 2 == 1 for h in hits))
                db.remove(10)
                self.assertNotEqual(db.search(vec(10), 1)[0][0], 10)
                db.checkpoint()
            with vecdb.VecDB(d, DIM, ["parity"], sync="none") as db:
                self.assertEqual(db.search([10.2, 0, 0, 0], 1)[0][0], 11)

    def test_open_existing(self):
        with tempfile.TemporaryDirectory() as d:
            with self.assertRaises(vecdb.VecDBError):
                vecdb.VecDB(d)  # no database there
            with vecdb.VecDB(d, DIM, ["year", "cat"], metric="cosine", sync="none") as db:
                db.insert(1, [1, 2, 0, 0], {"year": 2020})
                db.insert(2, [2, 1, 0, 0], {"year": 2021})
                hits = db.search([1, 1.9, 0, 0], 2)
            with vecdb.VecDB(d) as db:
                self.assertEqual((db.dim, db.attrs, db.metric), (DIM, ["year", "cat"], "cosine"))
                self.assertEqual(db.settings["M"], 16)
                self.assertEqual(db.search([1, 1.9, 0, 0], 2), hits)
                self.assertEqual(db.search([1, 0, 0, 0], 5, filter="year = 2021")[0][0], 2)
            for bad in ({"dim": 5}, {"dim": DIM, "metric": "l2"}, {"dim": DIM, "attrs": ["cat"]},
                        {"metric": "cosine"}, {"sync": "sometimes"}):
                with self.assertRaises(vecdb.VecDBError):
                    vecdb.VecDB(d, **bad)

    def test_search_stats_ef_and_vectors(self):
        with tempfile.TemporaryDirectory() as d:
            with vecdb.VecDB(d, DIM, ["parity"], sync="none") as db:
                self.assertEqual(db.search_with_stats(vec(1), 3)[1]["strategy"], None)  # empty
                for i in range(600):
                    db.insert(i, [i, i % 7, i % 11, 1], {"parity": i % 2})
                db.remove(0)
                self.assertEqual(db.stats(), {"live": 599, "deleted": 1, "log_records": 601, "maintenance_ok": True})
                for name in ("pre", "post", "strict", "permissive"):
                    hits, st = db.search_with_stats([300, 0, 0, 0], 5, "parity = 1", name)
                    self.assertEqual((st["strategy"], st["passing"], len(hits)), (name, 300, 5))
                    self.assertGreater(st["dist_comps"], 0)
                    self.assertGreater(st["ms"], 0)
                self.assertEqual(db.search_with_stats(vec(1), 5, "parity = 9")[1]["passing"], 0)
                low = db.search_with_stats(vec(300), 5, strategy="post", ef=5)[1]["dist_comps"]
                high = db.search_with_stats(vec(300), 5, strategy="post", ef=400)[1]["dist_comps"]
                self.assertLess(low, high)
                self.assertEqual(db.get_vector(8), [8, 1, 8, 1])
                with self.assertRaises(vecdb.VecDBError):
                    db.get_vector(0)

    def test_insert_many_compact_and_options(self):
        with tempfile.TemporaryDirectory() as d:
            with vecdb.VecDB(d, DIM, ["a", "b"], M=8, ef_construction=50, checkpoint_every=40) as db:
                self.assertEqual((db.settings["M"], db.settings["M0"], db.settings["ef_construction"]), (8, 16, 50))
                db.insert_many(range(30), [vec(i) for i in range(30)], [{"b": i % 3, "a": 1} if i % 2 else None for i in range(30)])
                self.assertEqual(db.stats()["log_records"], 30)
                self.assertEqual(sorted(h[0] for h in db.search(vec(0), 30, "a = 1 AND b = 0")), [3, 9, 15, 21, 27])
                for ids, vecs, attrs in (([50, 5], [vec(1)] * 2, None), ([50, 50], [vec(1)] * 2, None), ([50], [[1]], None),
                                         ([50], [vec(1)], []), ([50, 51], [vec(1)], None), ([50], [vec(1)], [{"z": 1}]),
                                         ([50], [[float("nan")] * 4], None), ([-1], [vec(1)], None)):
                    with self.assertRaises(vecdb.VecDBError):
                        db.insert_many(ids, vecs, attrs)
                self.assertEqual(db.stats()["live"], 30)  # a bad batch inserts nothing
                db.insert_many([], [])
                for i in range(10):
                    db.remove(i)
                self.assertEqual(db.stats()["log_records"], 0)  # the 40th write checkpointed
                self.assertEqual(db.stats()["deleted"], 10)
                db.compact()
                self.assertEqual(db.stats()["deleted"], 0)
                self.assertEqual(db.search(vec(12), 1)[0][0], 12)
            self.assertEqual(vecdb.VecDB(d).settings["M"], 8)
            for bad in ({"M": 1}, {"ef_construction": 0}, {"compact_at": 2}, {"checkpoint_every": -1}):
                with self.assertRaises(vecdb.VecDBError):
                    vecdb.VecDB(d + "/new", DIM, **bad)

    def test_huge_k_allocates_only_what_exists(self):
        with tempfile.TemporaryDirectory() as d:
            with vecdb.VecDB(d, DIM, sync="none") as db:
                for i in range(20):
                    db.insert(i, vec(i))
                import resource
                before = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
                self.assertEqual(len(db.search(vec(1), 2**31 - 1)), 20)
                self.assertLess(resource.getrusage(resource.RUSAGE_SELF).ru_maxrss - before, 50_000)  # KiB
                with self.assertRaises(vecdb.VecDBError):
                    db.search(vec(1), 2**31)

    def test_text_is_never_cut_short_or_ignored(self):
        with tempfile.TemporaryDirectory() as d:
            with vecdb.VecDB(d, DIM, ["a", "b"], sync="none") as db:
                for i in range(10):
                    db.insert(i, vec(i), {"a": i % 2, "b": i % 3})
                for bad in ("a = 1\0 AND b = 2", "\ud800", 0, False, [], {}, b"a = 1"):
                    with self.assertRaises(vecdb.VecDBError):  # a NUL used to drop the rest of the filter
                        db.search(vec(1), 10, bad)
                for bad in ("a", [("a", 1)], 5):
                    with self.assertRaises(vecdb.VecDBError):
                        db.insert(99, vec(1), bad)
            for bad in (["year\0x"], [1], [None], "year"):
                with self.assertRaises(vecdb.VecDBError):
                    vecdb.VecDB(d + "/new", DIM, bad)

    def test_closed_database_raises(self):
        with tempfile.TemporaryDirectory() as d:
            db = vecdb.VecDB(d, DIM, sync="none")
            db.close()
            db.close()
            for call in (lambda: db.search(vec(1)), lambda: db.insert(1, vec(1)), lambda: db.remove(1),
                         db.checkpoint, db.stats, lambda: db.get_vector(1)):
                with self.assertRaises(vecdb.VecDBError):
                    call()

    def test_errors(self):
        with tempfile.TemporaryDirectory() as d:
            with vecdb.VecDB(d, DIM, ["a"], sync="none") as db:
                db.insert(1, vec(1))
                with self.assertRaises(vecdb.VecDBError):
                    db.insert(1, vec(1))
                with self.assertRaises(vecdb.VecDBError):
                    db.remove(999)
                with self.assertRaises(vecdb.VecDBError):
                    db.search(vec(1), 1, filter="zzz=1")

    def test_compound_filters(self):
        with tempfile.TemporaryDirectory() as d:
            with vecdb.VecDB(d, DIM, ["year", "cat"], sync="none") as db:
                for i in range(10):
                    db.insert(i, vec(i), {"year": 2000 + i, "cat": i % 2})

                def ids(f):
                    return sorted(h[0] for h in db.search(vec(0), 10, filter=f))
                self.assertEqual(ids("year BETWEEN 2001 AND 2003"), [1, 2, 3])
                self.assertEqual(ids("cat = 1 AND year = 2001"), [1])
                self.assertEqual(ids("NOT cat = 1 AND (year = 2002 OR year IN [2004, 2005])"), [2, 4])
                self.assertEqual(ids(""), list(range(10)))
                for bad in ("year >", "year = ", "nope = 1", "year = -1"):
                    with self.assertRaises(vecdb.VecDBError):
                        db.search(vec(0), 1, filter=bad)

    def test_attribute_order_does_not_matter(self):
        with tempfile.TemporaryDirectory() as d:
            with vecdb.VecDB(d, DIM, ["year", "cat"], sync="none") as db:
                db.insert(1, vec(1), {"cat": 7, "year": 2009})
                db.insert(2, vec(2), {1: 7, 0: 2010})
                self.assertEqual([h[0] for h in db.search(vec(1), 5, filter="cat = 7")], [1, 2])
                self.assertEqual([h[0] for h in db.search(vec(1), 5, filter="year = 2010")], [2])

    def test_out_of_range_values_are_refused(self):
        with tempfile.TemporaryDirectory() as d:
            with vecdb.VecDB(d, DIM, ["year"], sync="none") as db:
                for value in (-1, 2**32, 1.5, "7", None):
                    with self.assertRaises(vecdb.VecDBError):
                        db.insert(1, vec(1), {"year": value})
                for bad_id in (-1, 2**64, 1.0):
                    with self.assertRaises(vecdb.VecDBError):
                        db.insert(bad_id, vec(1))
                    with self.assertRaises(vecdb.VecDBError):
                        db.remove(bad_id)
                with self.assertRaises(vecdb.VecDBError):
                    db.insert(1, vec(1), {"month": 1})
                with self.assertRaises(vecdb.VecDBError):
                    db.search(vec(1), -1)
                for bad in (float("nan"), float("inf")):
                    with self.assertRaises(vecdb.VecDBError):
                        db.insert(1, [bad, 0, 0, 0])
                self.assertEqual(db.search(vec(1), 5), [])  # nothing slipped in
                db.insert(2**64 - 1, vec(1), {"year": 2**32 - 1})
                self.assertEqual(db.search(vec(1), 5, filter="year = 4294967295")[0][0], 2**64 - 1)

    def test_numpy_optional(self):
        try:
            import numpy as np
        except ImportError:
            self.skipTest("numpy not installed")
        with tempfile.TemporaryDirectory() as d:
            with vecdb.VecDB(d, DIM, sync="none") as db:
                db.insert(7, np.array([1, 2, 3, 4], dtype=np.float64))
                self.assertEqual(db.search(np.array([1, 2, 3, 4], dtype=np.float32), 1)[0][0], 7)
                db.insert_many(np.arange(10, 15), np.arange(20).reshape(5, 4))
                self.assertEqual(db.get_vector(12), [8, 9, 10, 11])
                with self.assertRaises(vecdb.VecDBError):
                    db.insert_many([20], np.zeros((1, 5)))


if __name__ == "__main__":
    unittest.main()
