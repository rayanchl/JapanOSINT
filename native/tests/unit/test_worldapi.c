/* tests/unit/test_worldapi.c — core/worldapi.c, the /api/world routes.
 *
 * Offline: argument refusals (400s), the 404 for an unknown path, nearest /
 * search over rows inserted the way world-geonames-places stores them, and the
 * dossier composing sections by map layer from stored intel_items with the
 * per-section bound stated (total vs returned). No network: nothing here
 * reaches Wikidata, OSRM, OpenSanctions or JMA.
 *
 * JO_WORLDAPI_LIVE=1 additionally prints the live answers of the routes that
 * need the network (country, directions, jma-quake) for a manual check. */
#include "../../core/worldapi.c"
#include <assert.h>

static int g_fail = 0;
static void ok(int c, const char *w) {
  printf("%s  %s\n", c ? "  ok  " : "FAIL  ", w);
  if (!c) g_fail++;
}

static cJSON *call(db_handle *db, const char *path, const char *qs, int *st) {
  char *b = worldapi_route(db, "legacy", path, qs, 0, st);
  cJSON *j = b ? cJSON_Parse(b) : NULL;
  if (getenv("JO_WORLDAPI_LIVE")) printf("%s?%s -> %d %.1500s\n", path, qs, *st, b ? b : "(null)");
  free(b);
  return j;
}

static void exec(db_handle *db, const char *sql) {
  char *e = NULL;
  if (sqlite3_exec(db->h, sql, NULL, NULL, &e) != SQLITE_OK) {
    printf("sql failed: %s\n", e ? e : "?"); sqlite3_free(e); g_fail++;
  }
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  db_handle db;
  assert(db_open(&db, NULL, NULL) == 0);
  exec(&db, "DELETE FROM intel_items");
  int st = 0;
  cJSON *j;

  printf("-- the world-intel layers.def block resolves its members\n");
  {
    static const char *M[][2] = {
      { "world-geonames-places", "world-places" }, { "FEODO_GLOBAL", "malware-c2" },
      { "cyb-viriback-tracker", "malware-c2" }, { "world-c2intel-feeds", "malware-c2" },
      { "bbc-world", "news-geotagged" }, { "world-telegram", "telegram-geotagged" } };
    for (size_t i = 0; i < sizeof M / sizeof *M; i++) {
      const char *l = layertab_layer_for_source(M[i][0]);
      char w[160];
      snprintf(w, sizeof w, "%s -> %s (got %s)", M[i][0], M[i][1], l ? l : "none");
      ok(l && !strcmp(l, M[i][1]), w);
    }
  }

  printf("-- refusals\n");
  j = call(&db, "/places/nearest", "lat=95&lon=1", &st); ok(st == 400, "nearest: bad lat -> 400"); cJSON_Delete(j);
  j = call(&db, "/places/search", "q=", &st); ok(st == 400, "search: empty q -> 400"); cJSON_Delete(j);
  j = call(&db, "/places/country", "code=JPN", &st); ok(st == 400, "country: 3 letters -> 400"); cJSON_Delete(j);
  j = call(&db, "/places/directions", "from=1,2", &st); ok(st == 400, "directions: no to -> 400"); cJSON_Delete(j);
  j = call(&db, "/places/directions", "from=1,2&to=1,3&mode=plane", &st); ok(st == 400, "directions: bad mode -> 400"); cJSON_Delete(j);
  j = call(&db, "/sanctions", "q=ab", &st); ok(st == 400, "sanctions: short q -> 400"); cJSON_Delete(j);
  j = call(&db, "/dossier", "lat=1", &st); ok(st == 400, "dossier: no lon -> 400"); cJSON_Delete(j);
  j = call(&db, "/dossier/jma-quake", "", &st); ok(st == 400, "jma-quake: neither eid nor at -> 400"); cJSON_Delete(j);
  j = call(&db, "/nope", "", &st); ok(st == 404, "unknown path -> 404"); cJSON_Delete(j);

  printf("-- empty index is said, not guessed\n");
  j = call(&db, "/places/nearest", "lat=35.69&lon=139.7", &st);
  ok(st == 200 && cJSON_IsNull(cJSON_GetObjectItem(j, "place")) &&
     cJSON_GetNumberValue(cJSON_GetObjectItem(j, "index_size")) == 0 &&
     cJSON_GetObjectItem(j, "note"), "place null + index_size 0 + note");
  cJSON_Delete(j);

  printf("-- with stored rows\n");
  exec(&db,
    "INSERT INTO intel_items(uid,source_id,title,fetched_at,record_type,lat,lon,properties) VALUES"
    "('world-geonames-places|1850147','world-geonames-places','Tokyo','2026-12-09T00:00:00Z','geonames-place',35.69,139.692,"
    " json_object('geonameid','1850147','name','Tokyo','asciiname','Tokyo','country_code','JP','admin1_code','40',"
    " 'population','9733276','feature_code','PPLC','country_name','Japan','admin1_name','Tokyo')),"
    "('q1','USGS_EQ','M4.1 near Tokyo','2026-12-09T00:00:00Z','earthquake',35.70,139.71,'{}'),"
    "('q2','USGS_EQ','M3.0 far','2026-12-09T00:00:00Z','earthquake',35.80,139.90,'{}'),"
    "('q3','USGS_EQ','M5.0 out of radius','2026-12-09T00:00:00Z','earthquake',37.5,141.0,'{}')");
  worldplaces_invalidate();
  j = call(&db, "/places/nearest", "lat=35.6905&lon=139.7", &st);
  const cJSON *p = cJSON_GetObjectItem(j, "place");
  ok(st == 200 && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(p, "name")), "Tokyo") &&
     !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(p, "countryCode")), "JP") &&
     cJSON_GetObjectItem(p, "distance_km") && cJSON_GetObjectItem(p, "label"),
     "nearest: Tokyo with countryCode, distance_km, label");
  cJSON_Delete(j);
  j = call(&db, "/places/search", "q=tok&limit=3", &st);
  ok(st == 200 && cJSON_GetArraySize(cJSON_GetObjectItem(j, "results")) >= 1, "search: 'tok' finds Tokyo");
  cJSON_Delete(j);

  g_world_offline = !getenv("JO_WORLDAPI_LIVE");
  j = call(&db, "/dossier", "lat=35.69&lon=139.7&radius_km=50&per_section=1", &st);
  ok(st == 200, "dossier answers 200");
  int eq_total = -1, eq_ret = -1;
  const cJSON *s;
  cJSON_ArrayForEach(s, cJSON_GetObjectItem(j, "sections")) {
    const cJSON *items = cJSON_GetObjectItem(s, "items");
    const cJSON *it0 = cJSON_GetArrayItem(items, 0);
    const char *src = cJSON_GetStringValue(cJSON_GetObjectItem(it0, "source_id"));
    if (src && !strcmp(src, "USGS_EQ")) {
      eq_total = (int)cJSON_GetNumberValue(cJSON_GetObjectItem(s, "total"));
      eq_ret = (int)cJSON_GetNumberValue(cJSON_GetObjectItem(s, "returned"));
      ok(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(it0, "title")), "M4.1 near Tokyo"),
         "dossier: the nearest item of a section comes first");
    }
  }
  ok(eq_total == 2 && eq_ret == 1, "dossier: total counts the radius (2), returned is the bound (1)");
  ok(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(j, "place"), "name")), "Tokyo"),
     "dossier: place is the nearest town");
  cJSON_Delete(j);

  if (getenv("JO_WORLDAPI_LIVE")) {
    printf("-- live (manual)\n");
    cJSON_Delete(call(&db, "/places/country", "code=JP", &st));
    cJSON_Delete(call(&db, "/places/directions", "from=35.681,139.767&to=35.672,139.740", &st));
    cJSON_Delete(call(&db, "/places/directions", "from=35.681,139.767&to=35.672,139.740&mode=foot", &st));
    cJSON_Delete(call(&db, "/dossier/jma-quake", "at=2026-12-08T12:00:00%2B09:00", &st));
    const char *eid = getenv("JO_WORLDAPI_EID");
    if (eid) { char q[64]; snprintf(q, sizeof q, "eid=%s", eid); cJSON_Delete(call(&db, "/dossier/jma-quake", q, &st)); }
  }

  db_close(&db);
  printf(g_fail ? "\n%d FAILED\n" : "\nall passed\n", g_fail);
  return g_fail ? 1 : 0;
}
