# v1.1 against v1.0.1

Measured on 28 December 2026 on one machine: i9-13900H laptop, WSL2 Ubuntu 24.04, GCC 13.3, `release` preset. Other programs
were running, so differences under about 20 % mean nothing here. Both versions were measured with the same program, built in
both checkouts.

## One question, as a user waits for it

`scripts/measure_question.py`, 100,000 arXiv papers.

| | v1.0.1, `ask.py` | v1.1, the site |
|---|---|---|
| one question | **8,794 ms** | **4.77 ms** |
| starting PyTorch and loading the model | about 3.6 s (and more when the machine is busy) | once, at the start |
| starting `paper_search` and opening the database | about 1.0 s | once, at the start |
| embedding the text and reading 10 papers | 11 ms | 3.16 ms |
| vector search | 0.4 to 1.1 ms | 0.48 ms |
| HTTP, JSON, compression | | 1.13 ms |

The search was never the problem: it was 0.01 % of the wait. `ask.py` without a question now also keeps everything
loaded and answers further questions in about 10 ms.

## Operations (`tools/bench_ops.cc`, 40,000 vectors)

| | v1.0.1 | v1.1 |
|---|---|---|
| delete, 40,000 distinct attribute values (16-d) | 0.43 ms | 0.002 ms |
| search with a 10 % range over 40,000 distinct values | 0.176 ms | 0.112 ms |
| the same with 200,000 values | 1.26 ms | 0.95 ms |
| slowest search during `Compact()`, 64-d | 12,649 ms | 58 ms |
| searches finished during that `Compact()` | 2 | 165,284 |
| slowest search during `Checkpoint()`, 64-d | 218 ms (18,016 ms when the disk was busy) | 4 ms (320 ms when the disk was busy) |
| durable inserts per second, 128-d | 136 to 161, one fsync each | 2,203 to 3,291 in batches of 32; 4,175 to 4,262 in batches of 256 |

The graph search itself has no 10x left that we could find: 0.3 ms at 100,000 x 384-d is about 1,400 distance computations.

## Planner on clustered data (`tools/bench_planner.cc --set final --noise 2.0`)

60,000 x 128-d, overlapping clusters, 38 filters, 100 queries that were not used for tuning.

| `auto` | v1.0.1 | v1.1 |
|---|---|---|
| filters where it is clearly worse than the exact scan | 4 | 0 |
| mean recall@10 | 0.947 | 0.987 |
| lowest recall of any filter | 0.598 | 0.884 |
| mean time | 0.39 ms | 0.46 ms |

SIFT100k (15 filters, 1,000 queries) and SIFT1M (9 filters, 300 queries): the same recall at every point, to four digits; speed
within the noise. arXiv (10 filters, 1,000 queries): the same recall and the same number of distance computations.
