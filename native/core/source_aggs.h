/* core/source_aggs.h - per-source totals over intel_items, off the request path.
 *
 * The source pages (core/sourceapi.c) and /api/status (core/statusapi.c) show
 * how many items each source holds, how many are geocoded, how many are
 * engine notices and when the newest was fetched. Both computed it with one
 * `SELECT ... FROM intel_items GROUP BY source_id` - a full scan - on the
 * request path, sourceapi's every 10 s under a global mutex. On the 117 GB
 * database of 2026-12-06 one /api/sources/<id>/detail request was still
 * waiting after 15 minutes, and the scan was one more long reader the
 * write-ahead log could not be folded past.
 *
 * In the server, source_aggs_start() runs that aggregate in a background
 * thread on its own connection, in short rowid slices (each its own
 * statement, so no snapshot is held across the scan), every
 * JO_SOURCE_AGGS_SEC (default 900). Readers take the last completed result
 * and never wait for a scan; until the first one completes there is none,
 * and source_aggs_acquire() says so.
 *
 * Without the thread (unit tests, one-shot CLI commands) acquire() computes
 * on demand, at most once per `max_age_ms`, exactly as the callers did
 * before - so a test that writes an item and reads the page sees it.
 *
 * A page about ONE source does not need any of this: source_aggs_one()
 * counts that source through its index. */
#ifndef JO_SOURCE_AGGS_H
#define JO_SOURCE_AGGS_H

#include "db.h"

typedef struct {
  char id[256];
  long long items;         /* rows */
  long long geocoded;      /* lat IS NOT NULL */
  long long ungeocoded;    /* lat IS NULL */
  long long awaiting_geo;  /* lat IS NULL AND geom_source IS NULL */
  long long notices;       /* record_type LIKE 'collector-%' */
  char last_fetched[32];   /* MAX(fetched_at), "" when none */
} source_agg;

/* Start the background refresher (idempotent). JO_NO_SOURCE_AGGS_THREAD=1
 * disables it, which restores computing on demand. */
void source_aggs_start(void);

/* Read the totals. Holds a read lock until source_aggs_release(), so the
 * returned array (sorted by id) must not be used after that. Returns 1 with
 * *arr and *n set when totals are available, 0 when the background thread has not
 * finished its first pass (then *arr is NULL and *n 0). *built_ms, when not
 * NULL, is the wall-clock time the totals were computed (0 when none).
 * `db` and `max_age_ms` are used only when no thread runs. */
int  source_aggs_acquire(db_handle *db, long long max_age_ms,
                         const source_agg **arr, int *n, long long *built_ms);
void source_aggs_release(void);

/* bsearch in an array from acquire(). */
const source_agg *source_aggs_find(const source_agg *arr, int n, const char *id);

/* One source's totals, counted now through intel_items' source_id index.
 * Returns 0 on success (zero counts when the source holds nothing). */
int  source_aggs_one(sqlite3 *h, const char *id, source_agg *out);

#endif
