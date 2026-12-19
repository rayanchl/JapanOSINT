/* test_timeline_utc.c — GET /api/timeline day buckets are UTC days, and an
 * item whose published_at does not parse is placed at its fetched_at
 * (2026-12-13, audit of 2026-12-12).
 *
 * Holds, at the layer the route calls (timelineapi_query):
 *   1. a published_at with an offset is bucketed on its UTC day
 *      (23:30 at -02:00 on the 1st is 01:30 UTC on the 2nd);
 *   2. a published_at SQLite cannot read ("2026年12月1日") used to make the
 *      row vanish from every bucket and window; it now counts at fetched_at;
 *   3. meta states the rule: bucket_tz "UTC" and item_time. */
#include "../../core/timelineapi.h"
#include "../../core/db.h"
#include "../../third_party/cJSON.h"
#include "../../third_party/sqlite3.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put(db_handle *db, const char *uid, const char *pub, const char *fetched) {
  sqlite3_stmt *s;
  assert(sqlite3_prepare_v2(db->h,
    "INSERT INTO intel_items(uid,source_id,fetched_at,tenant_id,published_at,title)"
    " VALUES(?1,'tl-utc-test',?2,'ws-tl',?3,?1)", -1, &s, NULL) == SQLITE_OK);
  sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 2, fetched, -1, SQLITE_TRANSIENT);
  if (pub) sqlite3_bind_text(s, 3, pub, -1, SQLITE_TRANSIENT);
  else sqlite3_bind_null(s, 3);
  assert(sqlite3_step(s) == SQLITE_DONE);
  sqlite3_finalize(s);
}

static int bucket(const cJSON *buckets, const char *t) {
  const cJSON *b;
  cJSON_ArrayForEach(b, buckets) {
    const cJSON *bt = cJSON_GetObjectItem(b, "t");
    if (cJSON_IsString(bt) && !strcmp(bt->valuestring, t))
      return cJSON_GetObjectItem(b, "intel")->valueint;
  }
  return 0;
}

int main(void) {
  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  db_handle db = {0};
  assert(db_open(&db, NULL, NULL) == 0);

  put(&db, "tl|offset",   "2026-12-01T23:30:00-02:00", "2026-12-05T00:00:00.000Z");
  put(&db, "tl|unparsed", "2026年12月1日",              "2026-12-01T10:00:00.000Z");
  put(&db, "tl|nopub",    NULL,                         "2026-12-01T05:00:00.000Z");

  tenant_ctx t; memset(&t, 0, sizeof t);
  snprintf(t.tenant_id, sizeof t.tenant_id, "ws-tl");
  int st = 0;
  char *body = timelineapi_query(&db, &t,
      "since=2026-11-30&until=2026-12-04&bucket=day&limit=50", &st);
  assert(body && st == 200);
  cJSON *j = cJSON_Parse(body);
  assert(j);
  const cJSON *data = cJSON_GetObjectItem(j, "data");
  const cJSON *buckets = cJSON_GetObjectItem(data, "buckets");
  int d1 = bucket(buckets, "2026-12-01T00:00:00Z");
  int d2 = bucket(buckets, "2026-12-02T00:00:00Z");
  printf("  buckets: 12-01=%d 12-02=%d\n", d1, d2);
  assert(d2 == 1 && "an offset published_at is bucketed on its UTC day");
  assert(d1 == 2 && "an unparseable published_at counts at fetched_at");
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(data, "events")) == 3);
  const cJSON *meta = cJSON_GetObjectItem(j, "meta");
  assert(!strcmp(cJSON_GetObjectItem(meta, "bucket_tz")->valuestring, "UTC"));
  assert(cJSON_IsString(cJSON_GetObjectItem(meta, "item_time")));
  cJSON_Delete(j);
  free(body);
  printf("  UTC day buckets; unparseable published_at placed at fetched_at; meta says so: ok\n");

  db_close(&db);
  printf("test_timeline_utc: ok\n");
  return 0;
}
