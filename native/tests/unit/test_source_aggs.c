/* test_source_aggs.c — per-source totals over intel_items (core/source_aggs.c).
 *
 * WHAT IS BEING PROTECTED.
 *   1. on demand (no background thread), acquire() returns every source's
 *      items, geocoded / ungeocoded / awaiting-geocode, engine notices and the
 *      newest fetched_at, exactly as the GROUP BY the pages used to run;
 *   2. the array is sorted, and find() names a source or returns NULL;
 *   3. totals are reused while younger than max_age_ms, recomputed after;
 *   4. the background scan's rowid slices fold to the same totals as one
 *      scan (a source whose rows straddle slices is summed, not split);
 *   5. source_aggs_one() counts one source through its index, and a source
 *      with nothing is zero counts, not an error.
 *
 * Includes source_aggs.c directly (compute() is static), so run.sh links
 * every object except obj/core/source_aggs.o. */
#include "../../core/source_aggs.c"
#include "../../core/db.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put(sqlite3 *h, const char *uid, const char *src, const char *lat,
                const char *geom, const char *rtype, const char *fetched) {
  char sql[768];
  snprintf(sql, sizeof sql,
           "INSERT INTO intel_items(uid,source_id,title,fetched_at,record_type,lat,lon,geom_source)"
           " VALUES('%s','%s','t','%s','%s',%s,%s,%s)",
           uid, src, fetched, rtype, lat, lat, geom);
  char *err = NULL;
  if (sqlite3_exec(h, sql, NULL, NULL, &err) != SQLITE_OK) {
    fprintf(stderr, "insert failed: %s\n", err ? err : "?");
    exit(1);
  }
}

static void same(const source_agg *a, const source_agg *b) {
  assert(!strcmp(a->id, b->id));
  assert(a->items == b->items && a->geocoded == b->geocoded);
  assert(a->ungeocoded == b->ungeocoded && a->awaiting_geo == b->awaiting_geo);
  assert(a->notices == b->notices && !strcmp(a->last_fetched, b->last_fetched));
}

int main(void) {
  if (!getenv("JO_DB")) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  db_handle db;
  assert(db_open(&db, NULL, NULL) == 0);
  sqlite3 *h = db.h;

  /* zz-agg-a: 2 geocoded, 1 not geocoded and not yet tried, 1 of the 3 a notice.
   * zz-agg-b: 1 not geocoded but already tried (geom_source set). Interleaved
   * so that every source's rows straddle rowid slices of 1 and 2. */
  put(h, "a1", "zz-agg-a", "35.0", "NULL",     "event",                   "2026-12-01 00:00:00");
  put(h, "b1", "zz-agg-b", "NULL", "'nominatim'", "event",               "2026-12-03 00:00:00");
  put(h, "a2", "zz-agg-a", "36.0", "NULL",     "collector-fetch-failure", "2026-12-05 00:00:00");
  put(h, "a3", "zz-agg-a", "NULL", "NULL",     "event",                   "2026-12-02 00:00:00");

  /* 1, 2 */
  const source_agg *arr; int n; long long built = 0;
  assert(source_aggs_acquire(&db, 0, &arr, &n, &built) == 1);
  assert(n >= 2 && built > 0);
  for (int i = 1; i < n; i++) assert(strcmp(arr[i - 1].id, arr[i].id) < 0);
  const source_agg *a = source_aggs_find(arr, n, "zz-agg-a");
  const source_agg *b = source_aggs_find(arr, n, "zz-agg-b");
  assert(a && b && !source_aggs_find(arr, n, "zz-agg-none"));
  assert(a->items == 3 && a->geocoded == 2 && a->ungeocoded == 1 && a->awaiting_geo == 1);
  assert(a->notices == 1 && !strcmp(a->last_fetched, "2026-12-05 00:00:00"));
  assert(b->items == 1 && b->geocoded == 0 && b->ungeocoded == 1 && b->awaiting_geo == 0);
  assert(b->notices == 0 && !strcmp(b->last_fetched, "2026-12-03 00:00:00"));
  source_agg a_all = *a, b_all = *b;
  source_aggs_release();
  printf("  on demand: items, geocoding, notices and newest fetch per source: ok\n");

  /* 3. a fresh result is reused; an expired one is recomputed */
  put(h, "b2", "zz-agg-b", "34.0", "NULL", "event", "2026-12-04 00:00:00");
  assert(source_aggs_acquire(&db, 3600000, &arr, &n, NULL) == 1);
  assert(source_aggs_find(arr, n, "zz-agg-b")->items == 1);
  source_aggs_release();
  assert(source_aggs_acquire(&db, 0, &arr, &n, NULL) == 1);
  b = source_aggs_find(arr, n, "zz-agg-b");
  assert(b && b->items == 2 && b->geocoded == 1 && !strcmp(b->last_fetched, "2026-12-04 00:00:00"));
  b_all = *b;
  source_aggs_release();
  printf("  totals younger than max_age_ms are reused, older ones recomputed: ok\n");

  /* 4. slices fold to the one-scan totals */
  for (long slice = 1; slice <= 3; slice++) {
    int k = 0;
    source_agg *s = compute(h, slice, &k);
    assert(s);
    const source_agg *sa = source_aggs_find(s, k, "zz-agg-a");
    const source_agg *sb = source_aggs_find(s, k, "zz-agg-b");
    assert(sa && sb);
    same(sa, &a_all);
    same(sb, &b_all);
    free(s);
  }
  printf("  rowid slices of 1, 2 and 3 fold to the single-scan totals: ok\n");

  /* 5. one source through its index */
  source_agg one;
  assert(source_aggs_one(h, "zz-agg-a", &one) == 0);
  same(&one, &a_all);
  assert(source_aggs_one(h, "zz-agg-none", &one) == 0);
  assert(!strcmp(one.id, "zz-agg-none") && one.items == 0 && one.notices == 0 && !one.last_fetched[0]);
  printf("  source_aggs_one: same totals; an empty source is zero, not an error: ok\n");

  db_close(&db);
  printf("\nall passed\n");
  return 0;
}
