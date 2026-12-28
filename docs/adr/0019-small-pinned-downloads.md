# 0019: Dependencies are small downloads with checksums, not Git clones

**Decision (2026-12-28, 1.1).** CMake downloads the three files of CRoaring's official release (1.6 MB) and the source archives of
GoogleTest and Google Benchmark, each checked against a SHA-256. Versions are unchanged. Replaces ADR 0004.

**Why.** A build cloned CRoaring's repository: about 300 MB on disk, 293 MB of it benchmark data. And on a machine whose Git turns GitHub's
HTTPS addresses into SSH (a common setting), the clone waited forever for a key, with nothing on screen: `./run_site.sh` from a fresh
clone never started. A tag can also be moved; a checksum cannot.

**Consequence.** Git is not needed to build. A new version of a dependency needs its new checksum. The first configure still needs
internet, later ones do not: a file with the right checksum is not downloaded again.
