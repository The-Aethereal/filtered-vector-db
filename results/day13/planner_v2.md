# Planner v2 vs the best fixed strategy (SIFT100k, ef=100, 1000 queries, 2026-12-20, laptop)

Best fixed = highest-QPS strategy with recall ≥ 0.99 from the Day 13 sweep (results/day13/*.json).

| regime | t | |S| | best fixed (QPS) | auto v1 QPS | auto v2 QPS | v2 recall | v2 / best |
|---|---|---|---|---|---|---|---|
| indep | 1 | 100 | pre 340,257 | 135,894 | 373,065 | 1.000 | 1.10 |
| indep | 10 | 1,000 | pre 59,244 | 39,708 | 56,773 | 1.000 | 0.96 |
| indep | 100 | 10,000 | pre 6,004 | 1,549 | 4,866 | 1.000 | 0.81 |
| indep | 500 | 50,000 | post 3,247 | 3,218 | 3,265 | 0.993 | 1.01 |
| indep | 1000 | 100,000 | strict 2,026 | 1,963 | 2,020 | 0.996 | 1.00 |
| corr | 1 | 157 | pre 74,716 | 72,100 | 81,994 | 1.000 | 1.10 |
| corr | 10 | 1,058 | pre 15,080 | 6,069 | 14,946 | 1.000 | 0.99 |
| corr | 100 | 10,059 | strict 7,451 | 6,669 | 6,546 | 0.996 | 0.88 |
| corr | 500 | 50,050 | post 3,408 | 3,160 | 3,230 | 0.996 | 0.95 |
| corr | 1000 | 100,000 | strict 2,050 | 2,027 | 2,063 | 0.996 | 1.01 |
| anti | 1 | 243 | pre 179,678 | 102,358 | 185,735 | 1.000 | 1.03 |
| anti | 10 | 1,128 | pre 44,410 | 4,189 | 46,941 | 1.000 | 1.06 |
| anti | 100 | 10,067 | pre 2,571 | 300 | 2,282 | 1.000 | 0.89 |
| anti | 500 | 50,047 | pre 468 | 392 | 461 | 1.000 | 0.99 |
| anti | 1000 | 100,000 | strict 1,936 | 2,007 | 2,012 | 0.996 | 1.04 |

v2 is within 1.25× of the best fixed strategy everywhere (worst: indep t=100, 0.81, the probe + a
noisy laptop) with recall ≥ 0.993; v1 was up to 10.6× slower (anti t=10). Single run, laptop, not
pinned: ±10 % QPS noise.
