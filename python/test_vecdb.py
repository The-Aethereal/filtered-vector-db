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

    def test_numpy_optional(self):
        try:
            import numpy as np
        except ImportError:
            self.skipTest("numpy not installed")
        with tempfile.TemporaryDirectory() as d:
            with vecdb.VecDB(d, DIM, sync="none") as db:
                db.insert(7, np.array([1, 2, 3, 4], dtype=np.float64))
                self.assertEqual(db.search(np.array([1, 2, 3, 4], dtype=np.float32), 1)[0][0], 7)


if __name__ == "__main__":
    unittest.main()
