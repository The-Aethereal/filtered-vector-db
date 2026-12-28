"""Turns a sentence into the 384 numbers the papers were indexed with (all-MiniLM-L6-v2, 8-bit ONNX).

    python -m web.embed           downloads the model (23 MB) into web/var/model and checks it

The site works without it: see Searcher in app.py."""
import hashlib
import os
import sys
import time
import urllib.request

import numpy as np

REVISION = "1110a243fdf4706b3f48f1d95db1a4f5529b4d41"
BASE = "https://huggingface.co/sentence-transformers/all-MiniLM-L6-v2/resolve/%s/" % REVISION
FILES = {  # local name -> (remote path, SHA-256)
    "model.onnx": ("onnx/model_quint8_avx2.onnx", "b941bf19f1f1283680f449fa6a7336bb5600bdcd5f84d10ddc5cd72218a0fd21"),
    "tokenizer.json": ("tokenizer.json", "be50c3628f2bf5bb5e3a7f17b1f74611b2561a3a27eeab05e5aa30f411572037"),
}
DEFAULT_DIR = os.environ.get("VECDB_WEB_MODEL") or os.path.join(os.path.dirname(os.path.abspath(__file__)), "var", "model")


class Embedder:
    def __init__(self, path=DEFAULT_DIR, threads=1):
        import onnxruntime
        from tokenizers import Tokenizer
        o = onnxruntime.SessionOptions()
        o.intra_op_num_threads = threads  # one query is short: several requests at once scale better
        o.inter_op_num_threads = 1
        self._tok = Tokenizer.from_file(os.path.join(path, "tokenizer.json"))
        self._tok.no_padding()
        self._tok.enable_truncation(256)
        self._net = onnxruntime.InferenceSession(os.path.join(path, "model.onnx"), o,
                                                 providers=["CPUExecutionProvider"])

    def __call__(self, text):
        ids = np.array([self._tok.encode(text).ids], dtype=np.int64)
        words = self._net.run(None, {"input_ids": ids, "attention_mask": np.ones_like(ids),
                                     "token_type_ids": np.zeros_like(ids)})[0][0]
        v = words.mean(axis=0)
        return (v / np.linalg.norm(v)).astype(np.float32)


def available(path=DEFAULT_DIR):
    return all(os.path.exists(os.path.join(path, name)) for name in FILES)


def fetch(url, attempts=6):
    """The bytes at url. The host sometimes answers "too many requests", so wait and try again."""
    for i in range(attempts):
        try:
            with urllib.request.urlopen(url, timeout=60) as r:
                return r.read()
        except OSError as e:  # includes HTTP errors, time-outs and no network
            code = getattr(e, "code", None)
            if i + 1 == attempts or (code and code != 429 and code < 500):
                sys.exit("could not download %s: %s" % (url, e))
            wait = min(60, max(2 ** (i + 1), int((getattr(e, "headers", None) or {}).get("Retry-After") or 0)))
            print("  %s; trying again in %d s" % (e, wait), flush=True)
            time.sleep(wait)


def download(path=DEFAULT_DIR):
    os.makedirs(path, exist_ok=True)
    for name, (remote, want) in FILES.items():
        target = os.path.join(path, name)
        if os.path.exists(target) and hashlib.sha256(open(target, "rb").read()).hexdigest() == want:
            continue
        print("downloading", BASE + remote, flush=True)
        data = fetch(BASE + remote)
        got = hashlib.sha256(data).hexdigest()
        if got != want:
            sys.exit("%s: checksum %s, expected %s" % (remote, got, want))
        with open(target + ".tmp", "wb") as f:
            f.write(data)
        os.replace(target + ".tmp", target)
    print("model ready in", path)


if __name__ == "__main__":
    download()
