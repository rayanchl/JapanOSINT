/* tests/unit/test_snapshot_flush.c — a snapshot's supersede runs AFTER the
 * run's batched writes are flushed (2026-12-11).
 *
 * WHAT IS BEING PROTECTED.
 *   hpengine's `snapshot` rows (and hz_deepstate_frontlines.c) call
 *   ctx->supersede(ctx, cycle_start) from INSIDE run(). The scheduler's sink
 *   batches writes and flushes them only after run() returns, so at the moment
 *   supersede ran, this run's records still carried the PREVIOUS run's
 *   last_seen_at: every record of an UNCHANGED edition was deleted and then
 *   re-inserted by the flush. A re-insert is a new rowid, a new fetched_at,
 *   and the uid-keyed derived rows (embeddings, FTS) gone with the delete.
 *   The scheduler now records the request and executes it after
 *   intel_sink_flush(), and not at all when the flush refused a record (a
 *   partial store is not a complete edition).
 *
 *   1. Re-run of an unchanged edition: no row is deleted and re-inserted,
 *      measured by fetched_at, which an unchanged upsert keeps and a fresh
 *      insert resets (rowids do not show it: SQLite hands a re-inserted row
 *      the max rowid + 1 again, the same numbers). Measured on the scheduler
 *      before the fix (2be43209): fetched_at kept 0 of 5; after: 5 of 5.
 *   2. A record the new edition no longer holds IS deleted.
 *   3. A run whose records the sink refused supersedes nothing.
 *
 * Drives the public scheduler_run_source() with in-process fake sources, no
 * network, the same harness as test_sched_runline.c. */
#include "core/scheduler.h"
#include "core/intel.h"
#include "core/db.h"
#include "third_party/sqlite3.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static db_handle g_db;
static int g_n = 5;           /* records the fake edition holds this run */
static int g_bad = 0;         /* emit records the sink must refuse */

static long long q1(const char *sql) {
  sqlite3_stmt *s = NULL;
  long long v = -1;
  if (sqlite3_prepare_v2(g_db.h, sql, -1, &s, NULL) == SQLITE_OK && sqlite3_step(s) == SQLITE_ROW)
    v = sqlite3_column_int64(s, 0);
  sqlite3_finalize(s);
  return v;
}

/* The hpengine snapshot shape: emit the whole edition, then ask for the
 * records not seen since this cycle began to be removed. */
static int run_edition(const source_ctx *ctx, intel_sink *sink) {
  long long cycle_start = (long long)time(NULL);
  char k[32];
  for (int i = 0; i < g_n; i++) {
    intel_item it; memset(&it, 0, sizeof it);
    snprintf(k, sizeof k, "ed%d", i);
    it.remote_key = k; it.title = k; it.record_type = "unit-snapshot";
    sink->emit(sink, &it);
  }
  for (int i = 0; i < g_bad; i++) {
    intel_item it; memset(&it, 0, sizeof it);     /* no uid, no key: refused */
    it.title = "refused"; it.record_type = "unit-snapshot";
    sink->emit(sink, &it);
  }
  if (ctx->supersede) ctx->supersede(ctx, cycle_start);
  return 0;
}

static const source_def D_SNAP = { .id = "UNIT_SNAP_FLUSH", .collector = "unit",
  .name = "unit", .update_interval_sec = 3600, .run = run_edition };

#define SRC "source_id='UNIT_SNAP_FLUSH' AND record_type='unit-snapshot'"

int main(void) {
  const char *dbp = getenv("JO_DB");
  assert(dbp && "run.sh sets JO_DB to a scratch database");
  if (db_open(&g_db, dbp, NULL) != 0) return 2;
  int fails = 0;
#define CHECK(c, m) do { if (c) printf("  ok    %s\n", m); else { printf("  FAIL  %s\n", m); fails++; } } while (0)

  /* run 1: the edition lands */
  g_n = 5; g_bad = 0;
  scheduler_run_source(&g_db, &D_SNAP, NULL);
  CHECK(q1("SELECT COUNT(*) FROM intel_items WHERE " SRC) == 5, "run 1 stores the 5-record edition");

  /* The previous run was an interval ago: age its rows the way the clock would. */
  sqlite3_exec(g_db.h, "UPDATE intel_items SET last_seen_at='2020-01-01T00:00:00.000Z', "
                       "fetched_at='2020-01-01T00:00:00.000Z' WHERE " SRC, NULL, NULL, NULL);
  long long rid_before = q1("SELECT SUM(rowid) FROM intel_items WHERE " SRC);

  /* 1. the same edition again */
  scheduler_run_source(&g_db, &D_SNAP, NULL);
  long long n_after = q1("SELECT COUNT(*) FROM intel_items WHERE " SRC);
  long long rid_after = q1("SELECT SUM(rowid) FROM intel_items WHERE " SRC);
  long long first_kept = q1("SELECT COUNT(*) FROM intel_items WHERE " SRC
                            " AND fetched_at='2020-01-01T00:00:00.000Z'");
  printf("  measured: rows %lld, rowid sum %lld -> %lld, fetched_at kept %lld of 5\n",
         n_after, rid_before, rid_after, first_kept);
  CHECK(n_after == 5, "1: the unchanged edition still holds 5 rows");
  CHECK(first_kept == 5, "1: no row was deleted and re-inserted (fetched_at survives the re-run)");

  /* 2. the next edition drops ed4 */
  sqlite3_exec(g_db.h, "UPDATE intel_items SET last_seen_at='2020-01-01T00:00:00.000Z' WHERE " SRC,
               NULL, NULL, NULL);
  g_n = 4;
  scheduler_run_source(&g_db, &D_SNAP, NULL);
  CHECK(q1("SELECT COUNT(*) FROM intel_items WHERE " SRC) == 4 &&
        q1("SELECT COUNT(*) FROM intel_items WHERE " SRC " AND uid='UNIT_SNAP_FLUSH|ed4'") == 0,
        "2: the record the new edition no longer holds is removed");

  /* 3. a run whose store was partial removes nothing */
  sqlite3_exec(g_db.h, "UPDATE intel_items SET last_seen_at='2020-01-01T00:00:00.000Z' WHERE " SRC,
               NULL, NULL, NULL);
  g_n = 2; g_bad = 1;
  scheduler_run_source(&g_db, &D_SNAP, NULL);
  CHECK(q1("SELECT COUNT(*) FROM intel_items WHERE " SRC) == 4,
        "3: a refused record makes the store partial: nothing superseded");

  db_close(&g_db);
  printf("%s\n", fails ? "FAILED" : "all passed");
  return fails ? 1 : 0;
}
