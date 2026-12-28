#!/usr/bin/env python3
"""How often the site finds one paper from its number, its title, or a name in it: with and without the word search.

  web/var/venv/bin/python scripts/measure_names.py --data web/var/full

Both columns answer the same questions, made from random papers. The words of a question come from the paper it looks for, which
is how people search for a paper they remember, and also the easiest case for a search by words."""
import argparse
import os
import random
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from web import build, embed  # noqa: E402
from web.searcher import Searcher  # noqa: E402

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("--data", required=True)
ap.add_argument("--papers", type=int, default=1000)
ap.add_argument("--seed", type=int, default=1)
a = ap.parse_args()
s = Searcher(a.data, embed.Embedder(embed.DEFAULT_DIR))
rng = random.Random(a.seed)
asked = {"its arXiv number": [], "its exact title": [], "a name from its title and one more word": []}
for p in s.papers(rng.sample(range(s.count), min(a.papers, s.count))):
    title = build.plain(p["title"])
    asked["its arXiv number"].append((p["id"], p["arxiv_id"]))
    asked["its exact title"].append((p["id"], title[:300]))
    names = [w for w in re.findall(r"\w+", title) if len(re.findall("[A-Z]", w)) > 1]  # BERT, ImageNet, YOLOv3
    words = [w for w in re.findall(r"\w+", title) if len(w) > 4 and w not in names]
    if names and words and title != title.upper():
        asked["a name from its title and one more word"].append((p["id"], rng.choice(names) + " " + rng.choice(words)))
with_words, without = s._exact, lambda *args, **kw: []
print("%-42s %9s  %22s  %22s" % ("typed", "questions", "by meaning: first ten", "with words: first ten"))
for what, questions in asked.items():
    row = []
    for exact in (without, with_words):
        s._exact = exact
        places = [[r["id"] for r in s.search(text=text)["results"]] for _, text in questions]
        n = len(questions)
        row += [100 * sum(i in ids for (i, _), ids in zip(questions, places)) / n,
                100 * sum(ids[:1] == [i] for (i, _), ids in zip(questions, places)) / n]
    print("%-42s %9d  %6.1f %% (first %5.1f)  %6.1f %% (first %5.1f)" % (what, len(questions), *row))
