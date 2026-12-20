/* tests/unit/test_intel_detail_carry.c — DETAIL CARRIED OVER (core/intel.c detail_carry).
 * Built like tests/unit/run.sh builds a unit test: #includes core/intel.c and
 * links every other object of the tree except main.o and core/intel.o. */
#include "../../core/intel.c"
#include "../../core/db.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static db_handle db;
static int fails;
#define CHECK(c, msg) do { if (c) printf("  ok    %s\n", msg); \
  else { printf("  FAIL  %s\n", msg); fails++; } } while (0)

static char *text1(const char *q, const char *uid) {
  sqlite3_stmt *s; char *r = NULL;
  assert(sqlite3_prepare_v2(db.h, q, -1, &s, NULL) == SQLITE_OK);
  if (uid) sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(s) == SQLITE_ROW && sqlite3_column_type(s, 0) != SQLITE_NULL)
    r = strdup((const char *)sqlite3_column_text(s, 0));
  sqlite3_finalize(s);
  return r;
}

static int put(const char *src, const char *key, const char *props, const char *body,
               int geo, double lat, double lon) {
  intel_sink k = intel_sink_make(&db, src, NULL);
  intel_item it = {0};
  it.remote_key = key; it.title = "rec"; it.body = body;
  it.record_type = "t-rot"; it.properties_json = props;
  it.has_geo = geo; it.lat = lat; it.lon = lon;
  int r = k.emit(&k, &it);
  intel_sink_free(&k);
  return r;
}

int main(void) {
  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB\n"); return 2; }
  assert(db_open(&db, NULL, NULL) == 0);
  setenv("JO_SINK_BATCH", "1", 1);
  const char *U = "t-src|k1";
  /* The record as hpengine emits it deepened, and pending. */
  const char *deep = "{\"name\":\"a\",\"num\":\"1\",\"detail.who\":\"one\","
                     "\"detail_url\":\"https://x.test/rdet/1\"}";
  const char *pend = "{\"name\":\"a\",\"num\":\"1\",\"_detail_pending\":true}";
  const char *pend2 = "{\"name\":\"a2\",\"num\":\"1\",\"_detail_pending\":true}";

  /* 1. Run 1 deepens it (body + a coordinate from its detail). */
  put("t-src", "k1", deep, "detail body", 1, 35.5, 139.5);
  char *f0 = text1("SELECT fetched_at FROM intel_items WHERE uid=?1", U);
  char *h0 = text1("SELECT hex(content_hash) FROM intel_items WHERE uid=?1", U);
  usleep(5000);

  /* 2. Run 2 re-emits it pending, list unchanged: the merge reproduces the
   *    deepened record, so the write is an unchanged re-fetch. */
  put("t-src", "k1", pend, NULL, 0, 0, 0);
  char *p1 = text1("SELECT properties FROM intel_items WHERE uid=?1", U);
  char *f1 = text1("SELECT fetched_at FROM intel_items WHERE uid=?1", U);
  char *h1 = text1("SELECT hex(content_hash) FROM intel_items WHERE uid=?1", U);
  char *b1 = text1("SELECT body FROM intel_items WHERE uid=?1", U);
  char *g1 = text1("SELECT lat||','||lon FROM intel_items WHERE uid=?1", U);
  printf("  props after pending re-emit: %s\n", p1);
  CHECK(p1 && !strcmp(p1, deep), "pending re-emit of an unchanged list record keeps the stored detail byte for byte");
  CHECK(f0 && f1 && !strcmp(f0, f1) && h0 && h1 && !strcmp(h0, h1),
        "and is an UNCHANGED re-fetch (fetched_at and content hash unmoved)");
  CHECK(b1 && !strcmp(b1, "detail body") && g1 && !strcmp(g1, "35.5,139.5"),
        "body and native coordinate kept");
  usleep(5000);

  /* 3. Run 3: the list's own field changed, still pending: written, the
   *    detail carried, with _detail_carried_from naming run 1's fetch. */
  put("t-src", "k1", pend2, NULL, 0, 0, 0);
  char *p2 = text1("SELECT properties FROM intel_items WHERE uid=?1", U);
  char *f2 = text1("SELECT fetched_at FROM intel_items WHERE uid=?1", U);
  printf("  props after changed pending re-emit: %s\n", p2);
  char want[512];
  snprintf(want, sizeof want, "{\"name\":\"a2\",\"num\":\"1\",\"detail.who\":\"one\","
           "\"detail_url\":\"https://x.test/rdet/1\",\"_detail_carried_from\":\"%s\"}", f0);
  CHECK(p2 && !strcmp(p2, want), "a changed pending record is written with the detail and _detail_carried_from");
  CHECK(f2 && strcmp(f2, f0) > 0, "and that is a full write (fetched_at moved)");
  {
    char *fts = text1("SELECT body FROM intel_items_fts WHERE uid=?1", U);
    printf("  fts body: %s\n", fts ? fts : "(null)");
    CHECK(fts && strstr(fts, "detail"), "the search row indexes the carried body");
    free(fts);
  }
  usleep(5000);

  /* 4. The same again: unchanged now (the merge reproduces the carried row). */
  put("t-src", "k1", pend2, NULL, 0, 0, 0);
  char *f3 = text1("SELECT fetched_at FROM intel_items WHERE uid=?1", U);
  char *p3 = text1("SELECT properties FROM intel_items WHERE uid=?1", U);
  CHECK(f3 && !strcmp(f3, f2) && p3 && !strcmp(p3, want),
        "the next identical pending re-emit is unchanged and keeps the original fetch time");

  /* 5. A later run deepens it again: written in full, no marker. */
  const char *deep2 = "{\"name\":\"a2\",\"num\":\"1\",\"detail.who\":\"uno\","
                      "\"detail_url\":\"https://x.test/rdet/1\"}";
  put("t-src", "k1", deep2, "detail body", 1, 35.5, 139.5);
  char *p4 = text1("SELECT properties FROM intel_items WHERE uid=?1", U);
  CHECK(p4 && !strcmp(p4, deep2), "a re-deepened record is stored as fetched (no carried marker)");

  /* 6. A stored failed hop is not carried. */
  const char *U2 = "t-src|k2";
  put("t-src", "k2", "{\"name\":\"b\",\"_detail_error\":\"HTTP 500\","
      "\"detail_url\":\"https://x.test/rdet/2\"}", NULL, 0, 0, 0);
  put("t-src", "k2", "{\"name\":\"b\",\"_detail_pending\":true}", NULL, 0, 0, 0);
  char *p5 = text1("SELECT properties FROM intel_items WHERE uid=?1", U2);
  CHECK(p5 && !strcmp(p5, "{\"name\":\"b\",\"_detail_pending\":true}"),
        "a failed earlier hop is not carried; the pending record is stored as is");

  /* 7. A record never deepened stays pending. */
  put("t-src", "k3", "{\"name\":\"c\",\"_detail_pending\":true}", NULL, 0, 0, 0);
  put("t-src", "k3", "{\"name\":\"c\",\"_detail_pending\":true}", NULL, 0, 0, 0);
  char *p6 = text1("SELECT properties FROM intel_items WHERE uid=?1", "t-src|k3");
  CHECK(p6 && !strcmp(p6, "{\"name\":\"c\",\"_detail_pending\":true}"),
        "a record that was never deepened stays pending");

  /* 8. Under the default batching (records buffered, written at flush). */
  unsetenv("JO_SINK_BATCH");
  {
    intel_sink k = intel_sink_make(&db, "t-src", NULL);
    intel_item it = {0};
    it.remote_key = "k1"; it.title = "rec"; it.record_type = "t-rot";
    it.properties_json = pend2;
    k.emit(&k, &it);
    intel_sink_free(&k);
    char *p7 = text1("SELECT properties FROM intel_items WHERE uid=?1", U);
    CHECK(p7 && strstr(p7, "\"detail.who\":\"uno\"") && !strstr(p7, "_detail_pending"),
          "batched sink: a pending re-emit keeps the stored detail");
    free(p7);
  }
  free(f0); free(h0); free(p1); free(f1); free(h1); free(b1); free(g1);
  free(p2); free(f2); free(f3); free(p3); free(p4); free(p5); free(p6);
  db_close(&db);
  printf(fails ? "%d FAILURES\n" : "all passed\n", fails);
  return fails ? 1 : 0;
}
