/* test_camera_geocode.c — a geocoder miss is not final at once, and a name
 * geocode is never labelled "exact".
 *
 * Audit 2026-12-12: core/geoproxyapi.c answers an empty result both when no
 * provider knows a name and when every provider is down, and the pod stamped
 * geo_geocode_attempted_at on the first miss, so an outage was a permanent
 * miss on every row it touched. And a title that resolved to a ward centroid
 * was written geo_precision:"exact", geo_uncertain:0. Pinned, offline (the
 * write-back is called directly, no geocoder is reached):
 *   1. a miss counts and waits a day; the third miss is final;
 *   2. a hit whose geocoder type is an area is an area centroid, uncertain;
 *   3. a hit on a place is "geocoded-place-name", never "exact". */
#include "../../collectors/pod/camera_geocode_pod.c"
#include <assert.h>

static int g_fail;
static void ok(int c, const char *what) {
  printf("%s %s\n", c ? "  ok   " : "FAIL   ", what);
  if (!c) g_fail++;
}
static char *props_of(db_handle *db, const char *uid) {
  sqlite3_stmt *s; char *out = NULL;
  assert(sqlite3_prepare_v2(db->h, "SELECT properties FROM intel_items WHERE uid=?1", -1, &s, NULL) == SQLITE_OK);
  sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(s) == SQLITE_ROW && sqlite3_column_text(s, 0))
    out = strdup((const char *)sqlite3_column_text(s, 0));
  sqlite3_finalize(s);
  return out;
}

int main(void) {
  printf("test_camera_geocode\n");
  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  db_handle db = {0};
  assert(db_open(&db, NULL, NULL) == 0);
  char *err = NULL;
  assert(sqlite3_exec(db.h,
    "INSERT INTO intel_items(uid,source_id,title,record_type,properties,fetched_at)"
    " VALUES ('camera-discovery|u1','camera-discovery','Shibuya crossing','camera',"
    "         '{\"geo_precision\":\"city\"}','2026-12-01T00:00:00Z'),"
    "        ('camera-discovery|u2','camera-discovery','Minato','camera',"
    "         '{\"geo_precision\":\"city\"}','2026-12-01T00:00:00Z');",
    NULL, NULL, &err) == SQLITE_OK || (fprintf(stderr, "%s\n", err), 0));

  char *p = props_of(&db, "camera-discovery|u1");
  apply_result(&db, "camera-discovery|u1", p, 0, 0, 0, NULL, NULL, "2026-12-10T00:00:00Z");
  free(p);
  p = props_of(&db, "camera-discovery|u1");
  ok(p && !strstr(p, "geo_geocode_attempted_at") && strstr(p, "\"geo_geocode_misses\":1"),
     "first miss: counted, not final (an outage looks the same as a miss)");
  apply_result(&db, "camera-discovery|u1", p, 0, 0, 0, NULL, NULL, "2026-12-11T00:00:00Z");
  free(p);
  p = props_of(&db, "camera-discovery|u1");
  apply_result(&db, "camera-discovery|u1", p, 0, 0, 0, NULL, NULL, "2026-12-12T00:00:00Z");
  free(p);
  p = props_of(&db, "camera-discovery|u1");
  ok(p && strstr(p, "geo_geocode_attempted_at") && strstr(p, "\"geo_geocode_misses\":3"),
     "third miss on separate days: final");
  free(p);

  p = props_of(&db, "camera-discovery|u2");
  apply_result(&db, "camera-discovery|u2", p, 1, 35.65, 139.74, "nominatim", "administrative",
               "2026-12-10T00:00:00Z");
  free(p);
  p = props_of(&db, "camera-discovery|u2");
  ok(p && !strstr(p, "\"exact\"") && strstr(p, "geocoded-area-centroid") &&
     strstr(p, "\"geo_uncertain\":1"), "a ward/area hit is an area centroid, still uncertain");
  apply_result(&db, "camera-discovery|u2", p, 1, 35.659, 139.700, "nominatim", "attraction",
               "2026-12-10T00:00:00Z");
  free(p);
  p = props_of(&db, "camera-discovery|u2");
  ok(p && !strstr(p, "\"exact\"") && strstr(p, "geocoded-place-name") &&
     strstr(p, "\"geo_geocode_type\":\"attraction\""), "a place hit is a place-name geocode, never 'exact'");
  free(p);

  /* 4. the write-back touches only geo_* keys: a camera_upsert that changed
   *    the row after the pod read it is not overwritten by the stale copy. */
  p = props_of(&db, "camera-discovery|u2");               /* the pod's stale read */
  assert(sqlite3_exec(db.h,
    "UPDATE intel_items SET properties=json_set(properties,'$.seen_count',7)"
    " WHERE uid='camera-discovery|u2'", NULL, NULL, NULL) == SQLITE_OK);
  apply_result(&db, "camera-discovery|u2", p, 1, 35.66, 139.70, "gsi", "address",
               "2026-12-11T00:00:00Z");
  free(p);
  p = props_of(&db, "camera-discovery|u2");
  ok(p && strstr(p, "\"seen_count\":7") && strstr(p, "\"geo_provenance\":\"geocoded:gsi\""),
     "a concurrent upsert's keys survive the geocode write-back");
  free(p);

  /* 5. an outage is not a miss. */
  ok(geocode_outage(NULL), "no answer is an outage");
  ok(geocode_outage("{\"results\":[],\"provider\":null,\"error\":\"every geocoding provider failed\"}"),
     "the geoproxy's all-providers-failed answer is an outage");
  ok(!geocode_outage("{\"results\":[],\"provider\":null}"),
     "an empty answer from a provider that answered is a miss, not an outage");

  db_close(&db);
  printf("test_camera_geocode: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
