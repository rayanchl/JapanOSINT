/* test_worker_busy.c — a worker connection waits as long as the scheduler's.
 *
 * db_worker_open() serves POST /api/intel/sources/:id/run and the source-page
 * builders. It used db_attach's 5 s lock wait while the scheduler's 40 bulk
 * writers hold the WAL write lock, so a manual run's sources-row write failed
 * with "database is locked" ("could not record run on sources row") even
 * though the run itself had succeeded. It now takes the scheduler worker's
 * limit (JO_SCHED_DB_BUSY_MS, default 120 s) through the gate-aware handler. */
#include "../../core/db.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

int main(void) {
  db_handle db;
  assert(db_open(&db, NULL, NULL) == 0);
  unsetenv("JO_SCHED_DB_BUSY_MS");
  db_handle own;
  db_handle *w = db_worker_open(&own, &db);
  assert(w == &own && "a separate connection was opened");
  assert(db_busy_ms_get(w->h) == 120000 && "default matches the scheduler worker");
  db_worker_close(&own);

  setenv("JO_SCHED_DB_BUSY_MS", "7000", 1);
  w = db_worker_open(&own, &db);
  assert(w == &own);
  assert(db_busy_ms_get(w->h) == 7000 && "the same env var the scheduler reads");
  db_worker_close(&own);
  db_close(&db);
  printf("test_worker_busy: all passed\n");
  return 0;
}
