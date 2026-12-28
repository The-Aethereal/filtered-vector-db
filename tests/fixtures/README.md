# Databases written by v1.0.1

`v1.0.1/` holds five small databases made by the released v1.0.1 command line tool (`cli_*`) and
Python binding (`py_*`), so that `test_settings.cc` can prove that they still open and give the same
results. `*_wal` was never checkpointed; `*_snap` and `cli_l2` were. Never regenerate them with a
newer version.

Contents of each: dim 3, attributes `color, year`, ids 1 to 8 with vector `(i, i*i % 7, 9 - i)`,
`color = i % 2`, `year = 2000 + i`; id 8 is deleted. The CLI databases use `--M 4` (`cli_l2`: `--M 5`).
