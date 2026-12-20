# How-to: The crash-test harness

> Extracted from `Filtered_Vector_DB_20-Day_Roadmap_final.pdf` (Dec 19, 2026 edition). Machine-extracted text: if a line looks garbled, check that day in the PDF.

**Approach (process crashes).** crash_child opens the DB in a temp dir on local disk and
inserts vectors with deterministic ids (id i, vector = f(seed, i)). After each Insert returns
OK it writes i to stdout and flushes. The Python parent starts it, reads acked ids, sends
SIGKILL after a random 50–2,000 ms, records the last acked id, then reopens the DB in a
verifier and checks:

• every acked id is present, with the exact vector and attributes;
• no id beyond the last attempted insert exists (at most one un-acked record may
appear: it was logged but the ack didn’t arrive);

• Open() never fails, and a search on 100 queries runs without crashing;
• the reopened DB can accept new inserts and survive the next kill.
Randomly trigger Checkpoint() and Compact() in the child so kills land inside them. Use
a small configuration (dim = 16, M = 8, efC = 32): durability bugs don’t depend on
dimension, and replay stays fast. Add 20 iterations at dim = 128 so records span more 4 KB
pages. Run the 500 iterations as one sbatch job, several in parallel, each in its own temp dir
on local disk, so the job finishes well under 30 minutes.

**Approach (power loss).** In-process with FaultInjectionEnv: run a random workload, call
SimulatePowerLoss() at a random op (drops unsynced bytes, optionally keeps a random
contiguous prefix of them to simulate torn writes, and reverts renames whose directory
wasn’t synced), reopen with recovery, check the same invariants against what was
synced. Model only what the project does, append-only files and whole-file renames, so
each file needs just its synced length (~150 lines). No in-place overwrites, no page
tracking. If the simulator itself looks buggy, cross-check it against RecordingEnv’s call log.
Pitfall to state in the README: passing kill -9 tests proves nothing about fsync. A
WAL that never syncs passes them. Only the fault-injection run tests the fsync
placement. Prove it by temporarily deleting the Sync() call: the power-loss test must fail.
