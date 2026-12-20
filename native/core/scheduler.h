#ifndef JO_SCHEDULER_H
#define JO_SCHEDULER_H
#include "db.h"
#include "../source.h"
#include <time.h>
int  scheduler_run_source(db_handle *db, const source_def *d, const char *entity);

/* The scheduler's run bookkeeping, shared with the one other path that runs a
 * source: core/osint_dispatch.c's entity pivots. Each was a hand copy there
 * (or missing) until 2026-11-07. */
#include "httpclient.h"
const char *sched_run_status(int rc, long records, int hosts, int hosts_ok,
                             const char **why);
void sched_disclose_if_silent(intel_sink *sink, const source_def *d,
                              const char *entity, int rc, long n_emit,
                              long n_notices, http_client *http);
void sched_fetch_log_set_bytes(db_handle *db, long flid, unsigned long long bytes);
void sched_fetch_log_set_stored(db_handle *db, long flid, long stored, int exact);
void sched_sources_row_record(db_handle *db, const char *id, const char *status,
                              long records, long duration_ms, const char *why);
void scheduler_loop(db_handle *db);
/* Run scheduler_loop on a detached background thread so httpd_serve both
 * serves and refreshes collectors (parity with Node's in-process scheduler).
 * No-op if JO_NO_SCHED is set (serve-only / multi-instance / migration). */
void scheduler_start_background(db_handle *db);
/* Stop handing collectors to the worker pool and wait up to `wait_ms` for the
 * runs already executing to finish, so an emit() in progress completes its
 * transaction. Workers are detached and scheduler_loop never returns, so this
 * is a drain, not a join: it can return with runs still in flight, and it says
 * so on stderr when it does. Safe to call when the scheduler never started. */
void scheduler_stop_background(int wait_ms);

/* Skip-if-running, shared with callers outside the pool (the manual
 * POST /api/intel/sources/:id/run path in core/httpd.c). claim returns 0 when
 * the scheduler has `id` queued or running (or another claim holds it), and
 * otherwise marks it running so the pool will not start it until release.
 * Returns 1 when there is nothing to claim (no pool, unknown id) — release is
 * then a no-op. A claimed run gets a cancel slot that shutdown sets. */
int  scheduler_claim(const char *id);
void scheduler_release(const char *id);

/* Writes a short list of "<id>(<seconds held>s), ..." for every source
 * currently occupying a worker slot into `buf` (always NUL-terminated,
 * truncated silently at `cap`; "(nothing currently running)" when none is).
 * `exclude_id` (may be NULL) is left out — pass your own ctx->source_id so a
 * pod calling this from inside its own run() does not name itself.
 * Diagnostic only — see scheduler.c for why the wal-checkpoint pod needs it. */
void scheduler_running_summary(char *buf, size_t cap, const char *exclude_id);

/* The dispatcher's walk over the registry: position k -> source index, a
 * permutation of 0..n-1 whose consecutive members are far apart, so a queue
 * of rows is a queue of different hosts rather than one table's cluster. */
int sched_walk_stride(int n);
int sched_walk_index(int k, int n, int stride);

/* Seconds the wall clock moved that a steady clock did not, between two
 * readings of each — 0 when the difference is slew or rounding (under 5 s).
 * The dispatcher shifts its whole plan by a non-zero answer, so setting the
 * date neither freezes the fleet nor makes every source due at once. */
long sched_clock_step(time_t wall_prev, time_t wall_now,
                      long long steady_prev, long long steady_now);

/* First-run offset (seconds after boot) of the k-th of m scheduled sources in
 * one lane — see the boot ramp note in scheduler.c. Pure, for tests. */
long sched_boot_offset(int k, int m, int workers, long stag, long ramp,
                       long interval);

/* ── health-driven scheduling (no LLM) ───────────────────────────────────
 *
 * Per-source state persisted in `source_sched_state` so a restart does not
 * forget that a source has been dead for a week. The arithmetic is pure
 * (sched_state_apply / sched_state_interval / sched_priority take `now` as an
 * argument) so tests/unit/test_sched_backoff.c can drive it with a fake clock.
 *
 * This quarantine is DISTINCT from the repair pod's (sources.quarantined_until,
 * set by collectors/pod/collector_repair.c after failed LLM repair cycles and
 * cleared by an operator or by time). That one is a verdict on the collector
 * CODE; this one is a verdict on the UPSTREAM's recent behaviour and clears
 * itself on the first successful probe. /api/status reports both. */
typedef struct {
  int    consecutive_failures;   /* error runs since the last ok run          */
  int    consecutive_empties;    /* ok runs with 0 records since the last >0  */
  long   effective_interval;     /* seconds; a backoff only while failures > 0 */
  time_t backoff_until;          /* 0 = not backed off                         */
  int    quarantined;            /* health quarantine (not the repair pod's)   */
  time_t quarantined_at;
  time_t last_probe;             /* last run attempted while quarantined       */
  /* The cadence re-measured from the newest item this source stored, for a
   * source_def with adaptive_interval set (sched_freshness_measure); 0 =
   * not measured, or the rows carry no ISO date, and the declared interval
   * stands. Persisted so a restart does not drop a quiet feed back to its
   * authoring-time cadence. */
  long   freshness_interval;
  /* The stability measure (2026-12-06): consecutive COMPLETE reads that
   * changed nothing — no record new or different, no truncation notice, no
   * page_resume cycle left open. Reset to 0 by the first run that changes
   * anything. Only a static row (core/cadence.h) is stretched by it. */
  int    stable_runs;
  /* 1 while a page_resume / window cycle has a stored position: the row is
   * part-way through its collection, so it is neither static nor stable.
   * Read from source_sched_state.resume_token; never written from here. */
  int    cycling;
  /* When the source's state row was last written, i.e. when its last
   * scheduled run finished (source_sched_state.updated_at); 0 = never ran.
   * Read-only: sched_state_save stamps the column with its own `now`. */
  time_t last_run;
} sched_state;

typedef struct {
  long backoff_cap_sec;          /* JO_SCHED_BACKOFF_CAP_SEC,   default 86400 */
  int  quarantine_after;         /* JO_SCHED_QUARANTINE_AFTER,  default 12    */
  long quarantine_probe_sec;     /* JO_SCHED_QUARANTINE_PROBE_SEC, default 7d */
} sched_policy;

/* Policy from the environment (defaults above); clamps nonsense. */
void sched_policy_load(sched_policy *p);
/* Fold one run outcome into `st`. `status` is the fetch_log verdict ("ok" /
 * "error"); `records` the emit count. */
void sched_state_apply(sched_state *st, const sched_policy *p, long declared,
                       const char *status, long records, time_t now);
/* Seconds until the NEXT attempt after a run that ended at `now`: the
 * declared interval when healthy, the backed-off one after failures, the
 * probe cadence while quarantined. */
long sched_state_interval(const sched_state *st, const sched_policy *p,
                          long declared);
/* ── freshness-adaptive cadence (source_def.adaptive_interval) ─────────────
 * The bucket a newest-item age falls in, in seconds: ≤3 days → 3600,
 * ≤30 → 21600, ≤365 → 86400, else 604800. The same rule that set the
 * declared intervals of batches 43–48 at authoring time (tools/tune_intervals.py).
 * A negative age (no date) is 0 = unmeasured. Pure, for tests. */
long sched_freshness_bucket(double age_days);
/* The interval the arithmetic above should treat as "declared": the measured
 * freshness interval when the source is adaptive and one has been measured,
 * else the declared one. Pure, for tests. */
long sched_state_base(const sched_state *st, long declared, int adaptive);
/* A static row's base stretched by its stability: doubled once per stable
 * run, to at most twelve times `base` and cadence_stable_max(). Pure, for
 * tests. A base under CAD_STATIC_SEC is returned unchanged. */
long sched_stable_stretch(long base, int stable_runs);
/* THE base a row's cadence is composed from, before the policy:
 *   declared, raised to its static class (core/static_cadence.def) unless a
 *   cycle is in progress — and then held under CAD_STATIC_SEC so the cycle
 *   runs at the policy cadence;
 *   replaced by the measured freshness for an adaptive row (sched_state_base);
 *   stretched by its stability when static (sched_stable_stretch).
 * source_interval_default() applies the policy to it. */
long sched_row_base(const sched_state *st, const source_def *d);
/* Fold one run into the stability measure: a failed run changes nothing; a
 * run that changed any record resets it; a COMPLETE run (`complete`: no
 * truncation notice, no cycle left open) that stored records and changed none
 * adds one. Pure, for tests. */
void sched_stable_apply(sched_state *st, const char *status, long records,
                        long changed, int complete);
/* The row's cadence under all THREE mechanisms: an interval the operator set
 * for this one source (core/source_interval.h) when there is one; else the
 * measured base above with the operator's system-wide cadence policy
 * (core/cadence.h) applied on top — cadence_apply(sched_state_base(...)).
 * What the due-time loop, the boot ramp, the cancel window and the backoff
 * work from. */
long sched_row_interval(const sched_state *st, const source_def *d);
/* Seconds between attempts as the scheduler will actually space them:
 * sched_state_interval() over sched_row_interval() — the row's cadence under
 * all three mechanisms, stretched by backoff or the quarantine probe cadence.
 * 0 for a row that is not scheduled. THE figure to show as "runs every". */
long sched_next_delay(const sched_state *st, const sched_policy *p,
                      const source_def *d);
/* The instant a health hold ends — the next quarantine probe, else the end of
 * the backoff — or 0 when the row is under neither. */
time_t sched_hold_until(const sched_state *st, const sched_policy *p);
/* When the row is next due given that its last attempt was dispatched at
 * `last`: the health hold when there is one, else last + sched_next_delay().
 * 0 = not scheduled, or never ran and no hold (due now). The dispatcher, the
 * boot plan and the source pages all read this one function. */
time_t sched_next_due(const sched_state *st, const sched_policy *p,
                      const source_def *d, time_t last);
/* 1 for a maintenance pod (collector name begins with `_`): it runs in its
 * own lane and the system-wide cadence policy does not apply to it. */
int sched_is_pod(const source_def *d);
/* Newest ISO `published_at` among the source's stored intel_items, aged
 * against `now` and bucketed; 0 when the source stored nothing dated. One
 * index seek (idx_intel_items_source). */
long sched_freshness_measure(db_handle *db, const char *id, time_t now);
/* Ordering key for the run queue; lower runs first. `score` is the trust
 * score in 0..1 or <0 for unrated; `overdue_ratio` = seconds past due /
 * declared interval. */
double sched_priority(const sched_state *st, double score, double overdue_ratio);
/* Persistence. load_one leaves *st zeroed when there is no row. */
int  sched_state_load_one(db_handle *db, const char *id, sched_state *st);
int  sched_state_save(db_handle *db, const char *id, const sched_state *st,
                      long declared, time_t now);

/* 1 when the circuit breaker has this source benched (sources.quarantined_until
 * in the future). Shared with the entity-pivot path in core/osint_dispatch.c so
 * both entry points honour one answer — see the note at the definition. */
int sched_is_quarantined(db_handle *db, const char *id);

/* collectors/pod/wal_checkpoint_pod.c: the write-ahead-log checkpoint on its
 * own thread and connection, so it never waits for a maintenance worker.
 * Idempotent. JO_NO_WAL_THREAD=1 leaves only the scheduled pod. */
void wal_checkpoint_thread_start(void);

#endif
