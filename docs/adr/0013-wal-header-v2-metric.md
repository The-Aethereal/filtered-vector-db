# 0013: WAL header v2 records the metric

**Decision (2026-12-25).** The WAL segment header keeps its 28 bytes. The old u32 `version` field is
now `version` u16 (= 2) followed by `metric` u16 (0 L2, 1 inner product, 2 cosine). `VecDB::Open`
returns `InvalidArgument` if the recorded metric differs from `Options::metric`, before it applies a
record or changes a file.

**Why.** Only snapshots stored the metric (ADR 0012). A database that had never been checkpointed could
be reopened with another metric, and it returned wrong neighbours without an error.

**Compatibility.** Integers are little-endian, so a v1 header reads as version 1, metric 0. The
reader accepts it as "metric not recorded", and old databases still open. A v1 binary refuses a v2
segment ("unsupported version") instead of misreading it. Record format, record offsets and the
snapshot format are unchanged.

**Alternatives.** A separate metadata file needs its own atomic commit and crash tests. A longer
header moves every record offset for four bytes of information.
