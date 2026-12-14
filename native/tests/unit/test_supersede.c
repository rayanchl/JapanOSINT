/* tests/unit/test_supersede.c — core/supersede.c, the store half of a
 * snapshot row (hpengine.h `snapshot`): when a whole edition has been read,
 * the source's records not seen since the cycle began are deleted.
 *
 * WHAT IS BEING PROTECTED.
 *   1. Only THIS source's rows older than the cycle start go; a row seen during
 *      the cycle, and every other source's rows, stay.
 *   2. A row an analyst referenced (a case item) is never deleted.
 *   3. Its search-index row goes with it: a search must not find a record the
 *      store no longer holds.
 *   4. Batching: more rows than one batch are all deleted.
 *   5. THE GATE: the deletes are written inside the writer gate
 *      (db_writer_enter), so while another bulk writer holds it nothing is
 *      deleted, and everything is once it is released.
 *   6. THE last_seen_at STEP ($JO_LAST_SEEN_STEP_SEC, core/intel.c rec_write):
 *      an unchanged re-fetch of a row stamped within one step of now writes
 *      nothing; outside the step its last_seen_at moves; with the step 0 it
 *      moves every time.
 *   7. THE SCHEDULER'S CUT-OFF (core/scheduler.c sched_supersede) honours the
 *      step: a row re-read this cycle but left unstamped because it was seen
 *      within one step is NOT taken as gone; a row really dropped from the
 *      edition goes once its stamp is a step older than the cycle start; and
 *      a record still waiting in the sink's batch when the collector asks to
 *      supersede is written first, so its row is kept, not deleted and
 *      re-inserted. */
#include "../../core/supersede.h"
#include "../../core/intel.h"
#include "../../core/db.h"
#include "../../core/scheduler.h"
#include "../../lib/joclock.h"
#include "../../third_party/sqlite3.h"
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static db_handle g_db;

static long long q1(const char *sql) {
  sqlite3_stmt *s = NULL;
  long long v = -1;
  if (sqlite3_prepare_v2(g_db.h, sql, -1, &s, NULL) == SQLITE_OK && sqlite3_step(s) == SQLITE_ROW)
    v = sqlite3_column_int64(s, 0);
  sqlite3_finalize(s);
  return v;
}

static void put(intel_sink *k, const char *key, const char *title) {
  intel_item it = { .remote_key = key, .title = title, .record_type = "t-sup" };
  k->emit(k, &it);
}

/* Set a row's last_seen_at to `ago` seconds before now, in the stored shape. */
static void stamp_ago(const char *uid, long ago) {
  char iso[40], sql[256];
  jo_iso_fmt(time(NULL) - ago, 0, iso, sizeof iso);
  snprintf(sql, sizeof sql, "UPDATE intel_items SET last_seen_at='%s' WHERE uid='%s'", iso, uid);
  sqlite3_exec(g_db.h, sql, NULL, NULL, NULL);
}

/* The row's last_seen_at age in seconds (-1 when it has none / no row). */
static long long seen_age(const char *uid) {
  char sql[256];
  snprintf(sql, sizeof sql,
           "SELECT CAST(strftime('%%s','now') - strftime('%%s', last_seen_at) AS INTEGER)"
           " FROM intel_items WHERE uid='%s' AND last_seen_at IS NOT NULL", uid);
  return q1(sql);
}

static long long rowid_of(const char *uid) {
  char sql[256];
  snprintf(sql, sizeof sql, "SELECT rowid FROM intel_items WHERE uid='%s'", uid);
  return q1(sql);
}

/* 5: intel_supersede on a thread of its own while the main thread holds the
 * writer gate. */
static atomic_int g_sup_done;
static long long g_sup_n;
static void *sup_thread(void *arg) {
  (void)arg;
  g_sup_n = intel_supersede(&g_db, "SUP_G", "2025-01-01T00:00:00.000Z");
  atomic_store(&g_sup_done, 1);
  return NULL;
}

/* 7: a snapshot source whose edition is e1, e2 (and, on its first run, gone).
 * Each run emits its edition and then asks to supersede from the run's start,
 * as hpengine does at the end of a complete snapshot walk. */
static int g_snap_with_gone;
static long long g_snap_deleted;
static int run_snap(const source_ctx *ctx, intel_sink *sink) {
  long long cycle = (long long)time(NULL);
  const char *keys[] = { "e1", "e2", g_snap_with_gone ? "gone" : NULL };
  for (int i = 0; i < 3 && keys[i]; i++) {
    intel_item it = { .remote_key = keys[i], .title = keys[i], .record_type = "t-sup" };
    sink->emit(sink, &it);
  }
  g_snap_deleted = ctx->supersede ? ctx->supersede(ctx, cycle) : -2;
  return 0;
}
static const source_def D_SNAP = { .id = "SUP_SNAP", .collector = "unit",
  .name = "unit", .update_interval_sec = 3600, .run = run_snap };

int main(void) {
  const char *dbp = getenv("JO_DB");
  assert(dbp && "run.sh sets JO_DB to a scratch database");
  if (db_open(&g_db, dbp, NULL) != 0) return 2;
  int fails = 0;
#define CHECK(c, m) do { if (c) printf("  ok    %s\n", m); else { printf("  FAIL  %s\n", m); fails++; } } while (0)

  intel_sink a = intel_sink_make(&g_db, "SUP_A", NULL);
  intel_sink b = intel_sink_make(&g_db, "SUP_B", NULL);
  char key[32];
  for (int i = 0; i < 6100; i++) { snprintf(key, sizeof key, "old%d", i); put(&a, key, "old edition"); }
  put(&a, "kept-by-case", "old but referenced");
  put(&b, "other", "another source");
  intel_sink_flush(&a); intel_sink_flush(&b);
  /* The old edition was seen long ago. */
  sqlite3_exec(g_db.h, "UPDATE intel_items SET last_seen_at='2020-01-01T00:00:00.000Z'", NULL, NULL, NULL);
  put(&a, "new1", "new edition");
  intel_sink_flush(&a);
  /* The real schema: a case belongs to a tenant, a case item to a case. */
  int rc = sqlite3_exec(g_db.h,
    "INSERT OR IGNORE INTO tenants(id,slug,name) VALUES('t-sup','t-sup','t');"
    "INSERT INTO cases(id,tenant_id,name) VALUES('c-sup','t-sup','c');"
    "INSERT INTO case_items(case_id,ref_type,ref_id) VALUES('c-sup','intel_item','SUP_A|kept-by-case');",
    NULL, NULL, NULL);
  CHECK(rc == SQLITE_OK && q1("SELECT COUNT(*) FROM case_items WHERE ref_id='SUP_A|kept-by-case'") == 1,
        "fixture: a case references one old row");
  long long fts_before = q1("SELECT COUNT(*) FROM intel_items_fts_uid_map WHERE uid LIKE 'SUP_A|old%'");

  long long n = intel_supersede(&g_db, "SUP_A", "2025-01-01T00:00:00.000Z");
  CHECK(n == 6100, "1: every unreferenced row of the previous edition is deleted, across batches");
  CHECK(q1("SELECT COUNT(*) FROM intel_items WHERE uid='SUP_A|new1'") == 1, "1: a row seen this cycle stays");
  CHECK(q1("SELECT COUNT(*) FROM intel_items WHERE source_id='SUP_B'") == 1, "1: another source's rows stay");
  CHECK(q1("SELECT COUNT(*) FROM intel_items WHERE uid='SUP_A|kept-by-case'") == 1, "2: a row a case references stays");
  CHECK(fts_before >= 6100 && q1("SELECT COUNT(*) FROM intel_items_fts_uid_map WHERE uid LIKE 'SUP_A|old%'") == 0,
        "3: the deleted rows' search-index entries go with them");
  CHECK(intel_supersede(&g_db, "SUP_A", "2025-01-01T00:00:00.000Z") == 0, "4: a second call has nothing left to delete");

  intel_sink_free(&a); intel_sink_free(&b);

  /* 5. The gate. */
  {
    intel_sink g = intel_sink_make(&g_db, "SUP_G", NULL);
    for (int i = 0; i < 50; i++) { snprintf(key, sizeof key, "g%d", i); put(&g, key, "gated"); }
    intel_sink_flush(&g);
    intel_sink_free(&g);
    sqlite3_exec(g_db.h, "UPDATE intel_items SET last_seen_at='2020-01-01T00:00:00.000Z' "
                         "WHERE source_id='SUP_G'", NULL, NULL, NULL);
    db_handle c2;
    int ok = db_attach(&c2, dbp) == 0;
    db_writer_enter();
    pthread_t th;
    pthread_create(&th, NULL, sup_thread, NULL);
    usleep(400 * 1000);
    long long held = -1;
    if (ok) {
      sqlite3_stmt *s = NULL;
      if (sqlite3_prepare_v2(c2.h, "SELECT COUNT(*) FROM intel_items WHERE source_id='SUP_G'",
                             -1, &s, NULL) == SQLITE_OK && sqlite3_step(s) == SQLITE_ROW)
        held = sqlite3_column_int64(s, 0);
      sqlite3_finalize(s);
    }
    CHECK(!atomic_load(&g_sup_done) && held == 50,
          "5: while another writer holds the gate, nothing is deleted");
    db_writer_leave();
    pthread_join(th, NULL);
    CHECK(g_sup_n == 50 && q1("SELECT COUNT(*) FROM intel_items WHERE source_id='SUP_G'") == 0,
          "5: once the gate is released the whole stale edition goes");
    if (ok) db_close(&c2);
  }

  /* 6. The last_seen_at step, on an unchanged re-fetch. */
  {
    setenv("JO_LAST_SEEN_STEP_SEC", "3600", 1);
    intel_sink s = intel_sink_make(&g_db, "SUP_S", NULL);
    put(&s, "s1", "same text");
    intel_sink_flush(&s);
    stamp_ago("SUP_S|s1", 600);
    put(&s, "s1", "same text");
    intel_sink_flush(&s);
    long long age = seen_age("SUP_S|s1");
    CHECK(age >= 595 && age <= 610, "6: unchanged, stamped within the step: last_seen_at not written");
    stamp_ago("SUP_S|s1", 7200);
    put(&s, "s1", "same text");
    intel_sink_flush(&s);
    age = seen_age("SUP_S|s1");
    CHECK(age >= 0 && age <= 5, "6: unchanged, stamped outside the step: last_seen_at moves to now");
    setenv("JO_LAST_SEEN_STEP_SEC", "0", 1);
    stamp_ago("SUP_S|s1", 600);
    put(&s, "s1", "same text");
    intel_sink_flush(&s);
    age = seen_age("SUP_S|s1");
    CHECK(age >= 0 && age <= 5, "6: step 0: an unchanged re-fetch stamps every time");
    intel_sink_free(&s);
  }

  /* 7. The scheduler's cut-off. */
  {
    setenv("JO_LAST_SEEN_STEP_SEC", "3600", 1);
    g_snap_with_gone = 1;
    scheduler_run_source(&g_db, &D_SNAP, NULL);
    CHECK(q1("SELECT COUNT(*) FROM intel_items WHERE source_id='SUP_SNAP'") == 3,
          "7: fixture: the first edition is stored (e1, e2, gone)");
    /* The previous cycle ran 30 minutes ago: within one step. */
    stamp_ago("SUP_SNAP|e1", 1800); stamp_ago("SUP_SNAP|e2", 1800); stamp_ago("SUP_SNAP|gone", 1800);
    g_snap_with_gone = 0;
    scheduler_run_source(&g_db, &D_SNAP, NULL);
    CHECK(g_snap_deleted == 0 && q1("SELECT COUNT(*) FROM intel_items WHERE uid IN "
                                    "('SUP_SNAP|e1','SUP_SNAP|e2')") == 2,
          "7: rows re-read this cycle but left unstamped by the step are not superseded");
    long long a1 = seen_age("SUP_SNAP|e1");
    CHECK(a1 >= 1795 && a1 <= 1810, "7: (and they were indeed left unstamped)");
    CHECK(rowid_of("SUP_SNAP|gone") > 0,
          "7: a row dropped from the edition within one step of the cut-off waits a cycle");
    /* A cycle later: gone was last seen two hours ago; e1 is stale too but is
     * re-read by this run and still in the sink's batch when it supersedes. */
    stamp_ago("SUP_SNAP|gone", 7200);
    stamp_ago("SUP_SNAP|e1", 7200);
    long long r1 = rowid_of("SUP_SNAP|e1");
    scheduler_run_source(&g_db, &D_SNAP, NULL);
    /* The scheduler defers the delete until after the run's flush
     * (test_snapshot_flush), so supersede() answers 0 (request recorded) and
     * the deletion is read from the table. */
    CHECK(g_snap_deleted == 0 && rowid_of("SUP_SNAP|gone") < 0,
          "7: a row dropped from the edition goes once it is a step older than the cycle");
    long long ae1 = seen_age("SUP_SNAP|e1");
    CHECK(r1 > 0 && rowid_of("SUP_SNAP|e1") == r1 && ae1 >= 0 && ae1 <= 5,
          "7: a re-read record still in the batch is written before the supersede: kept, not re-inserted");
    CHECK(rowid_of("SUP_SNAP|e2") > 0, "7: the rest of the edition stays");
    unsetenv("JO_LAST_SEEN_STEP_SEC");
  }

  db_close(&g_db);
  printf(fails ? "\n%d FAILURES\n" : "\nall passed\n", fails);
  return fails ? 1 : 0;
}
