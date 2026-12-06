<!-- Current detailed rule set for: cadence policy. CLAUDE.md at the repo root is the summary; the text below is the full current rule text (moved verbatim). Dated history is in docs/history/, not here. -->

## Cadence policy

Every source declares `update_interval_sec`; one operator policy (`core/cadence.{c,h}`, `app_settings` keys `sched.global_interval_sec`/`min`/`max`, `GET`/`PUT /api/sources/cadence`) sits above. Compiled default: global 6 h (`CAD_DEFAULT_GLOBAL_SEC`); bootstrap vars `JO_SCHED_INTERVAL_SEC` etc. apply to an EMPTY database only. `JO_SCHED_WORKERS` defaults to 40 (owner's decision 2026-12-06; measured 2026-11-29: 96 gives 296 runs/min and one pass in 5.8 h, 24 gives 75/min, 40 itself unmeasured). Bulk writers queue on the writer gate (`db_writer_enter`, `db_set_busy_ms`, never `PRAGMA busy_timeout`); under load the sink leaves `simhash` NULL for the `simhash-backfill` pod. `JO_DB_SLOW_MS` names slow statements and long write transactions.

- `sched_row_interval()` is the one composition: per-source override (`core/source_interval.{c,h}`, `/api/sources/:id/interval`, settings key `interval_sec`) > `cadence_apply(sched_state_base(...))` (measured freshness inside, policy outside). Entity pivots (interval 0) are never touched.
- Rows with `adaptive_interval=1` are re-bucketed from the newest `published_at` after a run that worked; a refused fetch changes nothing.
- `sched_next_due()` is the one next-due function; `./bin/japanosint --schedule` prints it. Maintenance pods (kind POD) are exempt from the policy. A row the queue has no room for stays due.
- `cadence_exempt_reason()` (`core/cadence.c`) exempts pods, category `transport` and any declared interval under 3600 s (`CAD_DEFAULT_REALTIME_SEC`, key `sched.realtime_max_sec`), so `wolfx-eew` and `jma-tsunami` run at their own interval; rows declaring under 300 s (`SCHED_FRONT_SEC`) also get the 64 front-of-queue slots (`SCHED_RT_RESERVE`, `core/scheduler.c`).
- `JO_SCHED_WORKERS` is read once in `core/scheduler.c`: default 40 (owner's decision 2026-12-06; 96 was measured at 296 runs/min, 40 is unmeasured on the batched sink), clamp 1-256.
- Main's other scheduler rules: `sched_walk_index` strides the registry so one host's rows do not fill the queue; `sched_clock_step` shifts the plan on a wall-clock step; a restart does not refetch rows less than one interval old.

History: `docs/history/cadence-and-scheduling.md`.
