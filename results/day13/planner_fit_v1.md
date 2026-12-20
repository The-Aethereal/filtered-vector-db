# Planner v1 fit report

Source: results/day13/*.json, 60 points (50/50 fit/eval split)
Recall target: 0.90

Strategies with fit data: pre, post, strict, permissive

| log10 s | oracle | oracle us | table | table us | table recall | regret us | ok |
|---|---|---|---|---|---|---|---|
| -3.0 | pre | 13.4 | pre | 13.4 | 1.000 | 0.0 | yes |
| -2.0 | pre | 19.7 | pre | 19.7 | 1.000 | 0.0 | yes |
| -1.0 | strict | 134.2 | pre | 549.4 | 1.000 | 415.2 | yes |
| -0.5 | strict | 299.6 | pre | 2175.4 | 1.000 | 1875.8 | yes |
| 0.0 | strict | 487.9 | post | 512.3 | 0.996 | 24.5 | yes |

Cells compared: 5; table choice met the recall target in 5.
Total latency, table vs oracle: 3270.2 us vs 954.8 us (x3.43).
