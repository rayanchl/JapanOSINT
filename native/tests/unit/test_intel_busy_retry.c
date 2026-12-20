/* test_intel_busy_retry.c — a busy database does not cost a batch.
 *
 * batch_flush() used to try BEGIN IMMEDIATE once and free the batch when it
 * was refused: up to 64 records lost per refusal, 7 / 30 / 67 batches in a
 * 240 s scheduler run at 40 / 64 / 96 workers (measured 2026-12-01).
 *
 * Holds:
 *   1. a write lock released while the sink is retrying costs nothing: every
 *      record of the batch is stored and failed() is 0;
 *   2. THE CONTROL: with JO_SINK_BUSY_RETRIES=0 (the old single attempt) the
 *      same held lock loses the whole batch, and it is counted;
 *   3. a lock held past the retry bound is still counted as failed — the
 *      retry is bounded, it does not hang a worker for ever. */
#include "../../core/intel.c"
#include "../../core/db.h"

#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static db_handle db;
static const char *g_path;

typedef struct { int hold_ms; sqlite3 *h; } holder;

static void *hold_lock(void *arg) {
  holder *ho = arg;
  usleep((useconds_t)ho->hold_ms * 1000);
  assert(sqlite3_exec(ho->h, "COMMIT", NULL, NULL, NULL) == SQLITE_OK);
  return NULL;
}

/* Take the write lock on a second connection and release it after hold_ms. */
static pthread_t lock_for(holder *ho, int hold_ms) {
  ho->hold_ms = hold_ms;
  assert(sqlite3_open(g_path, &ho->h) == SQLITE_OK);
  assert(sqlite3_exec(ho->h, "BEGIN IMMEDIATE", NULL, NULL, NULL) == SQLITE_OK);
  pthread_t t;
  assert(pthread_create(&t, NULL, hold_lock, ho) == 0);
  return t;
}

static long long count(const char *src) {
  sqlite3_stmt *s; long long r = -1;
  assert(sqlite3_prepare_v2(db.h, "SELECT count(*) FROM intel_items WHERE source_id=?1",
                            -1, &s, NULL) == SQLITE_OK);
  sqlite3_bind_text(s, 1, src, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(s) == SQLITE_ROW) r = sqlite3_column_int64(s, 0);
  sqlite3_finalize(s);
  return r;
}

static long run(const char *src, int hold_ms) {
  holder ho;
  pthread_t t = lock_for(&ho, hold_ms);
  intel_sink k = intel_sink_make(&db, src, NULL);
  intel_sink_set_batch(&k, 8);
  for (int i = 0; i < 8; i++) {
    char key[32], title[64];
    snprintf(key, sizeof key, "r%d", i);
    snprintf(title, sizeof title, "busy retry record number %d", i);
    intel_item it = {0};
    it.remote_key = key; it.title = title; it.body = "body";
    it.record_type = "observation"; it.properties_json = "{\"n\":1}";
    k.emit(&k, &it);
  }
  intel_sink_flush(&k);
  long failed = intel_sink_failed(&k);
  pthread_join(t, NULL);
  sqlite3_close(ho.h);
  intel_sink_free(&k);
  return failed;
}

int main(void) {
  g_path = getenv("JO_DB");
  if (!g_path || !*g_path) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  assert(db_open(&db, NULL, NULL) == 0);
  /* A short busy_timeout so one attempt gives up quickly and the retry is
   * what the test measures. */
  sqlite3_exec(db.h, "PRAGMA busy_timeout=100;", NULL, NULL, NULL);

  /* 1. the lock is released while the sink is still retrying */
  unsetenv("JO_SINK_BUSY_RETRIES");
  assert(run("t-busy-a", 1500) == 0);
  assert(count("t-busy-a") == 8);
  printf("  a lock released during the retries costs no record: ok\n");

  /* 2. the control: one attempt, as before the fix */
  setenv("JO_SINK_BUSY_RETRIES", "0", 1);
  assert(run("t-busy-b", 1500) == 8);
  assert(count("t-busy-b") == 0);
  printf("  with retries off the same lock loses the batch, and it is counted: ok\n");

  /* 3. bounded: one retry (a 1 s pause) cannot outlast a 4 s lock */
  setenv("JO_SINK_BUSY_RETRIES", "1", 1);
  assert(run("t-busy-c", 4000) == 8);
  assert(count("t-busy-c") == 0);
  printf("  a lock held past the retry bound is counted as failed: ok\n");

  db_trace_release(db.h); sqlite3_close(db.h);
  printf("\nall passed\n");
  return 0;
}
