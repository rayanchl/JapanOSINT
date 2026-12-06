/* core/source_aggs.c - see source_aggs.h. */
#include "source_aggs.h"
#include "../lib/joclock.h"
#include "../third_party/sqlite3.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define AGG_COLS \
  "COUNT(*), SUM(lat IS NOT NULL), SUM(lat IS NULL), " \
  "SUM(lat IS NULL AND geom_source IS NULL), " \
  "SUM(record_type LIKE 'collector-%'), MAX(fetched_at)"

static pthread_rwlock_t g_rw = PTHREAD_RWLOCK_INITIALIZER;
static source_agg *g_arr;          /* sorted by id; owned; swapped under wrlock */
static int g_n;
static long long g_built_ms;
static atomic_int g_thread_on;     /* 1 once the background thread runs */

/* on-demand mode only: one computation at a time */
static pthread_mutex_t g_ondemand_mu = PTHREAD_MUTEX_INITIALIZER;

static int cmp_id(const void *a, const void *b) {
  return strcmp(((const source_agg *)a)->id, ((const source_agg *)b)->id);
}
static int key_id(const void *k, const void *e) {
  return strcmp((const char *)k, ((const source_agg *)e)->id);
}

static void fill_row(source_agg *r, sqlite3_stmt *st, int c0) {
  r->items        += sqlite3_column_int64(st, c0 + 0);
  r->geocoded     += sqlite3_column_int64(st, c0 + 1);
  r->ungeocoded   += sqlite3_column_int64(st, c0 + 2);
  r->awaiting_geo += sqlite3_column_int64(st, c0 + 3);
  r->notices      += sqlite3_column_int64(st, c0 + 4);
  const char *lf = (const char *)sqlite3_column_text(st, c0 + 5);
  if (lf && strcmp(lf, r->last_fetched) > 0)
    snprintf(r->last_fetched, sizeof r->last_fetched, "%s", lf);
}

/* ── an open-addressing table, so a slice's rows fold in O(1) each ──────── */
typedef struct { source_agg *v; size_t cap, n; } aggmap;
static size_t hash_s(const char *s) {
  size_t h = 1469598103934665603ULL;
  for (; *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211ULL; }
  return h;
}
static int map_grow(aggmap *m) {
  size_t nc = m->cap ? m->cap * 2 : 1u << 17;
  source_agg *nv = calloc(nc, sizeof *nv);
  if (!nv) return -1;
  for (size_t i = 0; i < m->cap; i++) {
    if (!m->v[i].id[0]) continue;
    size_t j = hash_s(m->v[i].id) & (nc - 1);
    while (nv[j].id[0]) j = (j + 1) & (nc - 1);
    nv[j] = m->v[i];
  }
  free(m->v);
  m->v = nv; m->cap = nc;
  return 0;
}
static source_agg *map_get(aggmap *m, const char *id) {
  if ((m->n + 1) * 2 > m->cap && map_grow(m) < 0) return NULL;
  size_t j = hash_s(id) & (m->cap - 1);
  while (m->v[j].id[0]) {
    if (!strcmp(m->v[j].id, id)) return &m->v[j];
    j = (j + 1) & (m->cap - 1);
  }
  snprintf(m->v[j].id, sizeof m->v[j].id, "%s", id);
  m->n++;
  return &m->v[j];
}

/* Scan intel_items in rowid slices of `slice` rows. Each slice is one
 * statement that is reset before the next, so the snapshot it reads is
 * released between slices. Returns a sorted array (caller frees) or NULL. */
static source_agg *compute(sqlite3 *h, long slice, int *out_n) {
  *out_n = 0;
  long long maxid = 0;
  sqlite3_stmt *st;
  if (sqlite3_prepare_v2(h, "SELECT max(rowid) FROM intel_items", -1, &st, NULL) != SQLITE_OK)
    return NULL;
  if (sqlite3_step(st) == SQLITE_ROW) maxid = sqlite3_column_int64(st, 0);
  sqlite3_finalize(st);
  if (sqlite3_prepare_v2(h,
        "SELECT source_id, " AGG_COLS " FROM intel_items "
        "WHERE rowid > ?1 AND rowid <= ?2 GROUP BY source_id", -1, &st, NULL) != SQLITE_OK)
    return NULL;
  aggmap m = {0};
  int ok = 1;
  for (long long lo = 0; ok && lo < maxid; lo += slice) {
    sqlite3_bind_int64(st, 1, lo);
    sqlite3_bind_int64(st, 2, lo + slice);
    int rc;
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
      const char *sid = (const char *)sqlite3_column_text(st, 0);
      if (!sid || !*sid) continue;
      source_agg *r = map_get(&m, sid);
      if (!r) { ok = 0; break; }
      fill_row(r, st, 1);
    }
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) ok = 0;
    sqlite3_reset(st);                       /* releases the snapshot */
  }
  sqlite3_finalize(st);
  if (!ok) { free(m.v); return NULL; }
  source_agg *out = malloc((m.n ? m.n : 1) * sizeof *out);
  if (!out) { free(m.v); return NULL; }
  size_t k = 0;
  for (size_t i = 0; i < m.cap; i++) if (m.v[i].id[0]) out[k++] = m.v[i];
  free(m.v);
  qsort(out, k, sizeof *out, cmp_id);
  *out_n = (int)k;
  return out;
}

static long env_long(const char *k, long dflt, long lo) {
  const char *e = getenv(k);
  long v = (e && *e) ? strtol(e, NULL, 10) : dflt;
  return v < lo ? lo : v;
}

static void publish(source_agg *arr, int n) {
  pthread_rwlock_wrlock(&g_rw);
  source_agg *old = g_arr;
  g_arr = arr; g_n = n; g_built_ms = jo_wall_ms();
  pthread_rwlock_unlock(&g_rw);
  free(old);
}

static void *agg_thread(void *vp) {
  (void)vp;
  db_handle own;
  db_handle *db = db_worker_open(&own, NULL);
  if (!db) {
    fprintf(stderr, "[source-aggs] could not open a connection; totals are computed on demand\n");
    atomic_store(&g_thread_on, 0);
    return NULL;
  }
  long every = env_long("JO_SOURCE_AGGS_SEC", 900, 60);
  long slice = env_long("JO_SOURCE_AGGS_SLICE", 50000, 1000);
  for (;;) {
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    int n = 0;
    source_agg *arr = compute(db->h, slice, &n);
    clock_gettime(CLOCK_MONOTONIC, &b);
    long secs = (long)(b.tv_sec - a.tv_sec);
    if (arr) {
      publish(arr, n);
      fprintf(stderr, "[source-aggs] totals for %d sources computed in %ld s\n", n, secs);
    } else {
      fprintf(stderr, "[source-aggs] scan failed after %ld s (%s); keeping the previous totals\n",
              secs, sqlite3_errmsg(db->h));
    }
    struct timespec ts = { .tv_sec = every, .tv_nsec = 0 };
    nanosleep(&ts, NULL);
  }
  return NULL;
}

void source_aggs_start(void) {
  static atomic_flag started = ATOMIC_FLAG_INIT;
  if (atomic_flag_test_and_set(&started)) return;
  const char *off = getenv("JO_NO_SOURCE_AGGS_THREAD");
  if (off && *off && strcmp(off, "0")) return;
  atomic_store(&g_thread_on, 1);
  pthread_t th;
  if (pthread_create(&th, NULL, agg_thread, NULL) == 0) pthread_detach(th);
  else {
    atomic_store(&g_thread_on, 0);
    fprintf(stderr, "[source-aggs] thread not started; totals are computed on demand\n");
  }
}

int source_aggs_acquire(db_handle *db, long long max_age_ms,
                        const source_agg **arr, int *n, long long *built_ms) {
  if (!atomic_load(&g_thread_on) && db && db->h) {
    /* on demand: the behaviour every caller had before the thread existed */
    pthread_mutex_lock(&g_ondemand_mu);
    pthread_rwlock_rdlock(&g_rw);
    int stale = !g_built_ms || jo_wall_ms() - g_built_ms >= max_age_ms;
    pthread_rwlock_unlock(&g_rw);
    if (stale) {
      int k = 0;
      source_agg *fresh = compute(db->h, 1L << 30, &k);   /* one slice: small databases */
      if (fresh) publish(fresh, k);
    }
    pthread_mutex_unlock(&g_ondemand_mu);
  }
  pthread_rwlock_rdlock(&g_rw);
  *arr = g_arr; *n = g_arr ? g_n : 0;
  if (built_ms) *built_ms = g_built_ms;
  return g_arr != NULL;
}

void source_aggs_release(void) { pthread_rwlock_unlock(&g_rw); }

const source_agg *source_aggs_find(const source_agg *arr, int n, const char *id) {
  if (!arr || n <= 0 || !id) return NULL;
  return bsearch(id, arr, (size_t)n, sizeof *arr, key_id);
}

int source_aggs_one(sqlite3 *h, const char *id, source_agg *out) {
  memset(out, 0, sizeof *out);
  snprintf(out->id, sizeof out->id, "%s", id ? id : "");
  sqlite3_stmt *st;
  if (sqlite3_prepare_v2(h, "SELECT " AGG_COLS " FROM intel_items WHERE source_id=?1",
                         -1, &st, NULL) != SQLITE_OK) return -1;
  sqlite3_bind_text(st, 1, id, -1, SQLITE_TRANSIENT);
  int rc = sqlite3_step(st);
  if (rc == SQLITE_ROW) fill_row(out, st, 0);
  sqlite3_finalize(st);
  return rc == SQLITE_ROW ? 0 : -1;
}
