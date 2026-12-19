# Storage: one writer thread, and operations split from the corpus (plan, 2026-12-13)

Owner's decisions this plan works inside (2026-12-12): **everything stays hot**
(no archive tier, no cold storage, no retention cut), **no PostgreSQL**, SQLite
stays the store; plan a **writer thread** and **two SQLite files**; small DB
fixes are done now (listed at the end, with what this plan leaves to later).

## 1. Current state, read from the code

**One file.** `data/japanmap.db` (or `$JO_DB`) holds everything: the corpus
(`intel_items`, `intel_items_fts*`, `intel_vec*`, `simhash_bands`, `entities*`,
`entity_mentions`, `entity_relationships`, the GTFS / ODPT / camera / media /
breach tables) and the operations data (`users`, `tenants`, `memberships`,
`tenant_api_keys`, `tenant_secrets`, `tenant_idp_connections`, `alert_rules`,
`alert_events`, `alert_deliveries`, `cases*`, `annotations`, `saved_searches`,
`search_history`, `audit_events`, `sources`, `source_settings`,
`collector_ttls`, `collector_url_overrides`, `source_sched_state`, `fetch_log`).
The live file is past 300 GB; on 2026-12-12 its `-wal` was 152 GB.

**Many writers, one lock.** SQLite allows one writer per file. In this
process the writers are:

- about 40 scheduler workers (`JO_SCHED_WORKERS`), each on its own connection
  (`db_attach`), writing through the batched sink (`core/intel.c`:
  `JO_SINK_BATCH` = 200 records or 8 MB or 500 ms per `BEGIN IMMEDIATE …
  COMMIT`, retried on BUSY by `intel_busy_retries`);
- the pods (`db_worker_open`): embedding backfill, simhash backfill, entity
  extraction and stats, supersede (`core/supersede.c`), WAL checkpoint, and
  others;
- the event loop and the off-loop API workers (logins, keys, cases, alerts,
  audit rows).

The in-process **writer gate** (`db_writer_enter/leave`, `core/db.c`) queues
the bulk writers (sink, supersede, simhash) so they take SQLite's lock one at
a time instead of spinning in busy handlers. The gate-aware busy handler
(`db_gate_busy`) makes every other connection wait for the gated writer
rather than fail. That keeps writes from being lost. It does not stop work
from being done while the lock is held: measured 2026-12-07 with
`JO_DB_LOCK_TRACE_MS`, the sink's simhash candidate query (`core/simhash.c`
`CAND_SQL`) held 82% of all write-lock time at 64 workers.

**Readers hold the log.** Every connection reads on its own. A checkpoint can
fold the log only up to the oldest snapshot still open, and SQLite restarts
the log from its first frame only when it is fully folded and no reader is in
it. With 40 workers always reading, the PASSIVE autocheckpoint never got
there, and TRUNCATE ran on a 60-300 s timer in attempts of 1-4 s. Since
2026-12-13 a WAL guard (`core/db.c`, `JO_DB_WAL_TRUNCATE_MB`) truncates the
log when it passes a size, with backoff, and logs the statements open 5 s or
more that hold it (no reader is interrupted: owner's decision 2026-12-14, a
stray reader is fixed where it appears). That bounds the log while readers let
it go. It does not fix the structure
that produced it.

**What sharing the file costs operations data:**

- A login, an API-key check or an audit row is a write queued behind corpus
  batches. Its busy wait is the corpus's, up to `JO_DB_BUSY_MS` (20 s).
- A corpus maintenance step is a whole-file step: an integrity check, a
  VACUUM (which would need 300 GB free and hours), an FTS rebuild, or a
  supersede of an 18-million-row edition.
- Backing up the 20 MB that matter most means copying 300 GB.
- The schema migrations at boot (`db_run_migrations`) run against the corpus
  even when only an operations table changed.

## 2. Design

### 2a. One writer thread per file

One thread owns the only **write** connection of a file. Every other
connection opens read-only (`SQLITE_OPEN_READONLY`, `PRAGMA query_only=1`) for
the corpus.

- **Jobs, not SQL strings.** A producer submits a typed write job into a
  bounded multi-producer queue:
  - a sink batch (the `pend` array `txn_write_once` takes today);
  - a supersede batch (uids already selected on a read connection);
  - simhash bands;
  - entity upserts;
  - `fetch_log` / `source_summary` rows.
  
  The writer pops jobs and groups them into one transaction, up to N jobs or
  T ms (**group commit**: one fsync for many producers, the thing
  `JO_SINK_BATCH` does per producer now). It commits and then completes each
  job's future with its own result code and per-record outcomes.
- **No scans on the writer.** Everything a job needs is read before
  submission, on the producer's read connection. Examples: the simhash
  candidates, the supersede candidates (already two-phase since 2026-12-12),
  and the probe for an unchanged re-fetch. The writer re-checks by primary
  key only. This is the rule `CAND_SQL` broke.
- **The sink keeps its contract.** `emit()` still answers -1 for a record that
  was not stored, through the same ledger (`intel_sink_failed`,
  `intel_sink_failed_pending`). It learns that from the job's future instead
  of its own `COMMIT`. A producer waits on its batch's future only at flush,
  which is where it waits on `COMMIT` today.
- **Backpressure, stated.** When the queue is full a producer blocks for a
  bounded time and then fails the batch into the ledger. It never drops the
  batch silently. The queue depth and the time producers spent waiting go on
  the heartbeat line.
- **The checkpoint belongs to the writer.** Between transactions the writer
  knows no write is in flight. It runs PASSIVE after each group, and TRUNCATE
  when the log passes the threshold, waiting for readers with no other writer
  queued behind it. The WAL guard thread folds into this.
- **The gate goes.** `db_writer_enter/leave` and `db_gate_busy` exist only
  because many connections write. With one writer they are removed, along
  with `intel_busy_retries` and the 120 s busy limit on workers.

### 2b. Two files: `operations.db` and `corpus.db`

| file | holds | written by | size |
|---|---|---|---|
| `operations.db` | users, tenants, memberships, keys, secrets, IdP, invites, quotas, alert rules / events / deliveries, cases, case items, annotations, saved searches, search history, search run owners, report templates, evidence, AOIs, watchlists, audit_events, sources, source_settings, collector_ttls / url_overrides / cache / anomaly / repair, source_sched_state, source_summary, fetch_log, `_registry_seed` | humans, admins, the scheduler's bookkeeping | MB to a few GB |
| `corpus.db` | intel_items + FTS + vec + simhash, entities + mentions + relationships + merges, GTFS / ODPT / station tables, camera / media / uploads, breach corpus, content snapshots | collectors and pods | 300+ GB, growing |

- Each file has its own writer thread (2a). An operations write never queues
  behind a corpus batch.
- Every read connection opens `corpus.db` and `ATTACH`es `operations.db AS
  ops`, so the cross-file reads that exist today keep working with a schema
  prefix. Examples: supersede's PROTECT list (`case_items`, `annotations`,
  `alert_events`, `evidence`, `media_assets`), tenant filters, and source
  metadata joins.
- **No transaction spans both files.** In WAL mode SQLite commits a
  multi-file transaction atomically per file, not across them. The places
  that write both today are:
  - alert evaluation on ingest (`alert_eval_on_item` writes `alert_events`
    from the sink);
  - evidence capture (`core/evidence.c`, from the HTTP hook);
  - `search_run_owners` and `search_history` written beside a search's
    intel rows.
  
  Each becomes a job to the operations writer, keyed so that a retry is
  idempotent (`alert_eval_cursor` already makes alert evaluation resumable).
  A crash between the two commits leaves either:
  - a corpus row with no alert event yet, which the cursor re-derives; or
  - an operations row naming a uid that does not exist yet, which every
    reader already tolerates (a case item pointing at a superseded uid is
    kept by design).
- `media_assets` and `evidence` reference corpus uids but are analyst
  decisions. They go to `operations.db`.
- Everything stays hot. Both files live on the same volume and are both open
  all the time. No row moves to colder storage.

## 3. Migration for a 300+ GB database

**Do not copy the corpus.** The existing file becomes `corpus.db` in place, and
only the operations tables move out.

1. **Stop the server.** Run a `wal_checkpoint(TRUNCATE)` with no readers (the
   boot checkpoint, `db_boot_checkpoint`, already does this). On a 152 GB
   log, expect this step to take on the order of an hour, and plan the
   window for it. Take a filesystem snapshot or copy for rollback if the
   volume allows; otherwise rely on step 5.
2. `ATTACH 'operations.db' AS ops`. Create the operations schema there from a
   new `core/schema_ops.sql`. Then `INSERT INTO ops.t SELECT * FROM main.t`
   per table, in one transaction per table. This is MBs to a few GB, minutes
   at most.
3. **Verify** per table: row count, and a hash over the primary keys and a
   content column, compared in both files. Any mismatch stops the migration
   with nothing dropped.
4. Rename `japanmap.db` to `corpus.db`, or keep the name and add
   `JO_OPS_DB` beside `JO_DB`. Bump `JO_SCHEMA_VERSION`. A binary that does
   not know the split refuses to open a split database
   (`file_ver > JO_SCHEMA_VERSION`, already enforced).
5. Keep the moved tables in the corpus file, renamed `_premove_<t>`, for one
   release. Drop them in the next migration, which leaves free pages for the
   corpus to reuse. **No VACUUM**: it would need as much free space as the
   file and hours with the writer locked. `PRAGMA freelist_count` reports
   the space being reused.
6. **Rollback** before step 5's drop: rename back and restore the moved tables
   from `_premove_*` (a script in `tools/`, written and tested on a scratch
   copy before the live run).

The **writer thread needs no data migration.** It is code only, behind
`JO_DB_WRITER_THREAD=1`, in phases:

1. the intel sink;
2. supersede and simhash;
3. entity writes and pods;
4. remove the gate.

Each phase is measured against the previous one (section 5) before the next
phase starts.

## 4. Risks

- **A wedged writer stops every write.** Mitigations: a watchdog on the job
  in flight (as for a scheduler run); a job that exceeds its budget is rolled
  back and failed into its producers' ledgers, never retried forever.
- **Latency.** A synchronous write (a login) waits for the group in flight.
  Mitigations: bound the group by time (T = 50 ms), and give the operations
  file its own writer (2b) so a login never waits on a corpus group.
- **Deadlock shapes.**
  - A producer that holds a read transaction on the corpus and waits for its
    job's future must not hold anything the writer needs. The writer needs
    no reader to finish except at TRUNCATE, which must use a bounded wait,
    as the guard does now.
  - A job must never submit another job and wait for it.
- **Cross-file atomicity** (2b): a crash leaves the two files one step apart.
  Every cross-file write is listed above with its re-derivation; a new one
  must be added to that list or rejected in review.
- **Tools and tests open one file.** Python tools (`native/tools/*.py`), the
  unit tests' seeded template, `--selftest`, the routing eval and
  `cleanup_stale_uids.py` all assume one path. Each needs `JO_OPS_DB` (or
  the ATTACH) before the split ships. `make unit` is the check.
- **Queue memory.** A sink batch can carry 8 MB of bodies. The queue bound
  must be in bytes as well as jobs.
- **Behaviour the gate gives today.** For example, `simhash` runs after the
  sink's commit in a second transaction. That behaviour must be reproduced
  by the job order, not assumed.

## 5. Measurement (before, after each phase)

- **Throughput:** runs/min and stored records/s at 40 workers. The scheduler
  heartbeat and the `[sched] … stored=` lines give them. Compare with the
  2026-11-29 numbers in `core/scheduler.c`.
- **Write-lock hold per transaction kind:** `JO_DB_LOCK_TRACE_MS`
  (`[dblock-agg]`), including `commit_ms`.
- **Writes refused:** `intel_sink_failed` totals and the run lines'
  `failed=`. The target is 0, as now.
- **WAL size over time:** the guard's `[wal] guard:` lines, plus the
  `-wal` file size sampled every minute. The target is a log that returns
  to 0 at least once an hour under full load without interrupting a reader.
- **Operations latency under full load:** p50/p99 of login, `/api/keys`,
  case writes and `/api/status`, with `tools/ci_concurrency_gate.sh` on a
  scratch copy.
- **Checkpoint completion rate:** truncations completed vs refused (the
  `db_wal_guard_stats` counters).

## 6. Done now (2026-12-13), outside this plan

- **The WAL guard** (`core/db.c`): size-triggered PASSIVE + TRUNCATE with
  backoff; the statements open 5 s or more are logged, none interrupted.
  Every line states the log and file size.
- **The automatic checkpoint is preserved** through the connection's wal hook
  (`JO_DB_WAL_AUTOCHECKPOINT`).
- **`last_seen_at` moves in steps** (`JO_LAST_SEEN_STEP_SEC`), so an unchanged
  re-fetch writes nothing within the step. Supersede's cut-off honours the
  step.
- **Supersede is two-phase**: the scan runs in a read transaction and the
  deletes are gated batches.
- **One trace callback per connection**: slow-statement, lock and
  open-statement tracing work together.
- **The default database is refused** without `JO_DB` (or `--serve`,
  `--sched`, `--live-db`).
- **Scheduler queue pop** walks a heap instead of scanning the queue.
- **HTTP connections are reused across runs** on a thread.
