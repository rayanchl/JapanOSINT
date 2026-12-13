# What held the write lock, and what batch 72 costs on disk (2026-12-07)

Two open items from 2026-12-05/06: what holds SQLite's write lock past the
workers' 30 s `busy_timeout` (the busy retry in `core/intel.c batch_flush`
made it harmless without explaining it), and what a whole month of batch 72's
English Prescribing Data snapshot costs. Every number below is labelled
**measured** or **projection**. Each scheduler run was done once, on a 4-CPU
container shared with other work, so a single run's throughput is one draw.

## A. The write lock

### Instrument

`core/dblocktrace.{c,h}`, opt-in with **`$JO_DB_LOCK_TRACE_MS=<ms>`** (new env
var; unset installs nothing). A `SQLITE_TRACE_PROFILE` callback on every
connection `db_open`/`db_attach` makes times each span in which the
connection's transaction state is `SQLITE_TXN_WRITE`, prints spans at least
that long, and every 10 s prints totals (`[dblock-sum]`) and hold time per
transaction kind, keyed by its first non-BEGIN statement (`[dblock-agg]`).
Pinned by `tests/unit/test_dblocktrace.c` (unset = nothing counted; a held
300 ms transaction is counted as >= 300 ms; a read transaction is not a hold).

What it cannot separate, and says so: an autocommit write's time includes its
own busy wait (`AC:` keys, `autocommit_incl_wait=1`); a COMMIT's time includes
an automatic checkpoint run after the lock is released (`commit_ms`).

**The first version was wrong and is why the method note matters**: it started
a span at the start of the statement that took the lock, so a `BEGIN IMMEDIATE`
that waited 30 s read as a 30 s hold — 397 "holds" over 10 s that were really
waiters. The span now starts when the lock is HELD.

### Runs (64 workers, `JO_SCHED_RAMP_SEC=0`, `JO_SINK_BUSY_RETRIES=0`, fresh DB, `--sched`)

| run | change | secs | runs | runs/s | batches refused | lock held | longest BEGIN wait |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | none (first, flawed tracer) | 260 | 495 | 1.9 | 35 | — | — |
| 2 | none (load avg 8 from other work) | 240 | 469 | 2.0 | 25 | no txn > 2.24 s | — |
| 3 | none | 240 | 580 | 2.4 | 12 | 219.7 s of ~230 s (95%) in 8,757 txns | 30.1 s; 584 > 5 s, 56 > 20 s |
| 4 | in-process FIFO gate on the sink (not shipped) | 240 | 527 | 2.2 | 0 | 201.7 s of ~230 s | 0.73 s |
| 5 | gate, attribution | 180 | 475 | 2.6 | 0 | 148.6 s of ~170 s | 1.5 s |
| 6 | **simhash fix, no gate** | 240 | **1,234** | **5.1** | **0** | 199 s of ~230 s (87%) in 33,532 txns | 11.2 s; 42 > 5 s, 0 > 20 s |

All **measured**. Run 6 stored 1,023,329 rows.

### The holder

Not one long transaction: run 2 found none over 2.24 s. The lock was
**saturated** (run 3: held 95% of the time) and SQLite's busy handler is a
sleep-and-poll loop, not a queue, so with the lock that busy a waiter can lose
every look for 30 s. Run 5 attributed the time (measured):

| transaction (first statement) | hold | count | per txn |
| --- | --- | --- | --- |
| `SELECT tenant_id,simhash,cluster…` (the sink's simhash transaction) | **121.5 s (82%)** | 2,694 | 45 ms |
| `SELECT i.content_hash, EXI…` (the sink's row transaction) | 26.2 s | 2,758 | 9.5 ms |

The simhash transaction is `batch_flush`'s second write
(`simhash_on_item_segmented` per row). Its candidate query `CAND_SQL`
(`core/simhash.c`) was `… WHERE i.uid IN (four band lookups) AND
i.tenant_id=?5 … LIMIT ?7`, and SQLite's planner chose
`idx_intel_items_tenant_tsnorm`: it walked EVERY row of the tenant testing
`uid IN (…)`, stopping only at the LIMIT, which a record with no
near-duplicate never reaches. On run 5's 158,266-row database a no-match lookup
took **25 ms against 1–2 ms** by the uid index (measured, sqlite3 CLI, three
reads each). The cost grows with the corpus, and it ran under the write lock.

**Fix**: `+i.tenant_id=?5` keeps the tenant column out of index selection; the
plan is `SEARCH i USING INDEX sqlite_autoindex_intel_items_1 (uid=?)`.
`tests/unit/test_simhash_candidate_plan.c` asserts the plan (fails against the
old line, confirmed) and that the tenant filter still holds (a near row in
another tenant is not a candidate). After (run 6): the simhash transaction is
51.6 s over 16,608 (3.1 ms each), throughput 2.4 → 5.1 runs/s, 0 refused
batches with the retry switched off.

### Not shipped, and why

A process-wide FIFO ticket lock around the sink's transactions (run 4: 0
refused, max BEGIN wait 0.73 s) removes the starvation but adds no capacity and
adds an unbounded in-process wait. The simhash fix removes the cause; the busy
retry stays as the fallback.

### What is still open

* The lock is still ~87% held at 5 runs/s (run 6), now mostly by the row
  transaction itself. More workers, a larger corpus or a slower disk can bring
  refusals back; the busy retry covers a batch, **but autocommit writes have
  no retry**: in runs 2 and 3, single-statement `INSERT INTO fetch_log`,
  `source_sched_state` and `content_snapshots` writes waited up to 30.35 s
  (`AC:` keys), and one that times out is lost. Not fixed here.
* One run per configuration; runs/s also depends on which upstreams answered.
* Other `uid IN (SELECT …)` queries (`core/translate.c:668`,
  `core/nearapi.c:193`) were not checked for the same plan; neither runs in a
  sink write transaction.

## B. Batch 72's snapshot row (`UK_NHSBSA_EPD_LATEST_MONTH`)

### Measured (three `--run`s of one 20,000-line request each, `JO_PAGE_MAX=1`, one scratch DB)

* Each run: 2 requests (the dataset page, one SQL page), **19.65 MB**
  transferred, **12.0–12.2 s**, 20,000 emitted / 20,000 stored (+1 notice),
  resuming 20,000 lines further on.
* Database growth after `wal_checkpoint(TRUNCATE)`: **115.4 MB and 115.1 MB**
  per 20,000 lines = **5.76 KB a stored line**. By table at 60,000 lines:
  `intel_items` 120.8 MB, `intel_items_fts_content` 78.5, `_fts_data` 41.3,
  `idx_intel_items_pub` 18.0, `tenant_tsnorm` 10.4, uid autoindex 8.4,
  `fts_uid_map` + its index 16.8, others ~16. `properties` averages 1,445
  bytes a row.
* `published_at` is NULL and `record_type` is `prescribing-line`, so under
  the embedding pod's default rules every line was eligible (`ROW_DATE` falls
  back to `fetched_at`, inside `JO_EMBED_SINCE_DAYS` = 180).
* Supersede, emulated in the sqlite3 CLI on a copy (the same statements as
  `core/supersede.c`, one 5,000-row batch): pick 7 ms, FTS delete 145 ms, uid
  map 7 ms, `intel_items` 67 ms, COMMIT 412 ms — about 0.65 s a batch. The pick
  runs `idx_intel_items_subsrc` in rowid order, so the old month (lower rowids)
  comes first and the batches do not rescan the new month.
* After deleting 10,000 lines: 46.8 MB on SQLite's freelist and the file size
  unchanged. `auto_vacuum` is 0 in this tree, so **supersede never returns
  space to the disk**; the next month reuses it.

### Projection (arithmetic on the above; not measured end to end)

* **A month: 18,028,354 × 5.76 KB ≈ 104 GB**, not the 55 GB the row's
  description said (that figure was never measured).
* **Two-month peak ≈ 208 GB**, and the file stays at that high-water mark.
  This container's disk is 252 GB with ~53 GB free. A deployment that enables
  this row needs that space, or it fills the volume — the condition this tree
  records as having corrupted `intel_items_fts` once.
* A cycle: 902 requests, ~17.7 GB transferred; at `page_max = 100` a run of
  ~20 min a day (if deeper keyset pages cost what page 1–3 did, unmeasured),
  so ~9 runs (days) per month.
* Supersede of a month: ~3,606 batches × ~0.65 s ≈ 40 min of write-lock time
  (per-batch cost measured on a 372 MB database; on a 200 GB one the FTS
  delete may cost more — unmeasured).
* **Embedding, before the guard**: the pod sends at most
  `JO_EMBED_MAX_PER_RUN` = 2,000 rows per 120 s tick = 1.44 M a day, so a
  month is ~12.5 days of the embedder while ingest arrives at ~2 M a day; the
  delta walks `fetched_at` oldest first, so every other source's new rows
  queue behind it. At 1,024 dimensions × 4 bytes a vector is ~4 KB, ~74 GB a
  month on top of the 104 GB (vec0 overhead not measured; the embedding
  server's real throughput not measured — none runs here).

### Guard (implemented)

`prescribing-line` joins the embedding pod's default exclusion list
(`core/embed_pod.c` `SEL_TYPE`, and the coverage block's description). The
rows stay stored and full-text searchable; an operator who wants them embedded
names the type in `JO_EMBED_RECORD_TYPES`. `tests/unit/test_embed_pod.c`
(eligibility test) now inserts a `prescribing-line` row and asserts it is not
embedded and not counted eligible — fails without the change (confirmed). The
row's description and the table's header now state the measured size.

### Not done (proposed)

* A free-space check before a `snapshot` row starts a cycle (refuse and
  disclose when free space is below ~2× the measured month), or disabling the
  row by default until an operator opts in. Both are decisions for the owner.
* The two lookup pivots also use `prescribing-line` and are now excluded from
  embedding too; a separate record type for them would keep them in.
* Whether these rows are simhash-clusterable (title ~58 chars, empty body) was
  not checked; with the fix above the cost per row is a few ms either way.

## Gates

Build 0 `warning:`/`error:` lines; `make hptest` all passed; `make
lint-sources` OK; `JO_UNIT_MATCH=` `test_dblocktrace`,
`test_simhash_candidate_plan`, `test_intel_busy_retry`, `test_embed_pod` all
passed. New env var: `JO_DB_LOCK_TRACE_MS`.

## Proposed CLAUDE.md paragraph

**What held the write lock was the simhash candidate query scanning the
tenant** (2026-12-07, `docs/infra-lock-and-batch72-2026-12-07.md`). No single
transaction held SQLite's write lock past 2.24 s at 64 workers; the lock was
held 95% of the time, and SQLite's busy handler polls rather than queues, so a
waiter could lose for 30 s. `$JO_DB_LOCK_TRACE_MS` (`core/dblocktrace.c`,
opt-in) attributed 82% of the hold time to the sink's simhash transaction,
whose `CAND_SQL` was planned through `idx_intel_items_tenant_tsnorm` and walked
the whole tenant for every record with no near-duplicate (25 ms against 1 ms at
158,266 rows, growing with the corpus). `+i.tenant_id` keeps the uid index
(`test_simhash_candidate_plan`); with the retry off, 64 workers went from 12–35
refused batches and ~2.2 runs/s to 0 and 5.1 runs/s in one 240 s run. The lock
is still ~87% held, and **autocommit writes (fetch_log, source_sched_state)
have no retry** and waited up to 30 s, so that is the next thing to look at.
**Batch 72's month is ~104 GB, not 55** (5.76 KB a stored line measured over
60,000 lines), the two-month peak ~208 GB, and supersede returns nothing to
the disk (`auto_vacuum` off); `prescribing-line` is out of the embedding pod's
default set, because embedding a month would take ~12.5 days of the embedder
and ~74 GB more. **A tracer's first span boundary is a claim**: the first
version counted a `BEGIN IMMEDIATE`'s wait as a hold and reported waiters as
holders.
