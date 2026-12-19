/* tests/unit/test_worldmobapi.c — core/worldmobapi.c, /api/world/{aviation,cameras}.
 *
 * Offline. Pins:
 *   - every argument refusal is answered before any network call: a hex that
 *     is not six hex digits, a callsign outside 2..8 alphanumerics, a resolve
 *     URL of 280+ bytes, an unknown route (404), a missing argument;
 *   - camera details read the camera store only: by intel uid, or by a
 *     camera_uid looked up as "camera-discovery|<uid>"; unknown ids are left
 *     out (never a placeholder), a repeated id answers once, the row's columns
 *     override same-named keys in properties, a missing lat/lon is null;
 *   - the 200-id bound and the empty list are refusals, not silent truncation.
 * Nothing here reaches adsb.lol, hexdb, adsbdb or a camera page. */
#include "../../core/worldmobapi.c"
#include <assert.h>

static int g_fail = 0;
static void ok(int c, const char *w) {
  printf("%s  %s\n", c ? "  ok  " : "FAIL  ", w);
  if (!c) g_fail++;
}

static void exec(db_handle *db, const char *sql) {
  char *e = NULL;
  if (sqlite3_exec(db->h, sql, NULL, NULL, &e) != SQLITE_OK) {
    printf("sql failed: %s\n", e ? e : "?"); sqlite3_free(e); g_fail++;
  }
}

static void refused(const char *what, const char *arg, int want, const char *label) {
  int st = 0;
  char *b = worldmob_lookup(what, arg, &st);
  cJSON *j = b ? cJSON_Parse(b) : NULL;
  ok(st == want && cJSON_IsString(cJSON_GetObjectItem(j, "error")), label);
  cJSON_Delete(j);
  free(b);
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);

  printf("-- lookup refusals (no network)\n");
  refused("live", "abc", 400, "live: 3-char hex -> 400");
  refused("live", "abcdeg", 400, "live: non-hex digit -> 400");
  refused("aircraft", "abcdef0", 400, "aircraft: 7 chars -> 400");
  refused("route", "A", 400, "route: 1-char callsign -> 400");
  refused("route", "JAL-123", 400, "route: punctuation -> 400");
  refused("route", "ABCDEFGHI", 400, "route: 9 chars -> 400");
  refused("teleport", "x", 404, "unknown route -> 404");
  {
    char big[300];
    memset(big, 'a', sizeof big - 1);
    big[sizeof big - 1] = 0;
    refused("resolve", big, 400, "resolve: 299-byte url -> 400");
  }
  {
    int st = 0;
    char *b = worldmob_lookup(NULL, "abcdef", &st);
    ok(st == 400 && b, "lookup: NULL route -> 400");
    free(b);
    b = worldmob_lookup("live", NULL, &st);
    ok(st == 400 && b, "lookup: NULL argument -> 400");
    free(b);
  }

  printf("-- camera details\n");
  db_handle db;
  assert(db_open(&db, NULL, NULL) == 0);
  exec(&db, "DELETE FROM intel_items");
  exec(&db,
    "INSERT INTO intel_items(uid,source_id,title,summary,link,fetched_at,record_type,lat,lon,properties) VALUES"
    "('cam-a','jartic-cameras','Route 1 Shinagawa','live','https://example.invalid/a','2026-12-10T00:00:00Z',"
    " 'camera',35.6,139.7,json_object('title','stale title','stream','hls','lat',1)),"
    "('camera-discovery|cd-9','camera-discovery','Harbour cam',NULL,NULL,'2026-12-10T00:00:00Z',"
    " 'camera-discovery',NULL,NULL,'not json'),"
    "('news-1','bbc-world','not a camera',NULL,NULL,'2026-12-10T00:00:00Z','news',1,1,'{}')");

  int st = 0;
  char *b = worldmob_camera_details(&db, " cam-a ,cd-9,news-1,missing,cam-a", &st);
  cJSON *j = b ? cJSON_Parse(b) : NULL;
  cJSON *cams = cJSON_GetObjectItem(j, "cameras");
  ok(st == 200 && cJSON_IsObject(cams), "details -> 200 {cameras:{}}");
  ok(cJSON_GetArraySize(cams) == 2, "two cameras: unknown and non-camera ids left out, repeat answered once");
  cJSON *a = cJSON_GetObjectItem(cams, "cam-a");
  ok(a && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(a, "title")), "Route 1 Shinagawa"),
     "row title overrides properties.title");
  ok(a && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(a, "stream")), "hls"),
     "other properties are kept");
  ok(a && cJSON_GetNumberValue(cJSON_GetObjectItem(a, "lat")) == 35.6, "row lat overrides properties.lat");
  cJSON *d = cJSON_GetObjectItem(cams, "cd-9");
  ok(d && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(d, "uid")), "camera-discovery|cd-9"),
     "camera_uid resolves through camera-discovery|<uid>");
  ok(d && cJSON_IsNull(cJSON_GetObjectItem(d, "lat")) && cJSON_IsNull(cJSON_GetObjectItem(d, "summary")),
     "missing lat / summary are null, never a guess");
  ok(!cJSON_GetObjectItem(cams, "missing") && !cJSON_GetObjectItem(cams, "news-1"),
     "no placeholder for an unknown id");
  cJSON_Delete(j);
  free(b);

  b = worldmob_camera_details(&db, "", &st);
  ok(st == 400, "details: empty ids -> 400");
  free(b);
  {
    char ids[1024] = "";
    for (int i = 0; i < 201; i++) strcat(ids, i ? ",x" : "x");
    b = worldmob_camera_details(&db, ids, &st);
    ok(st == 400, "details: 201 ids -> 400 (stated bound, not a silent cut)");
    free(b);
  }

  db_close(&db);
  printf(g_fail ? "test_worldmobapi: %d FAILED\n" : "test_worldmobapi: all passed\n", g_fail);
  return g_fail ? 1 : 0;
}
