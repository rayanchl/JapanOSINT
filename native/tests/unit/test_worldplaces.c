/* tests/unit/test_worldplaces.c — core/worldplaces.c, the GeoNames index.
 *
 * Ported from the stale Node port's world-places.test.js (nearestPlace,
 * searchPlaces): the nearest town weighs size against distance, search ranks
 * exact > prefix > word then size, the country/region points are derived and
 * labelled, an empty store is an honest empty, and text geotagging matches
 * whole capitalised words only. Rows are inserted the way the
 * world-geonames-places feed stores them. */
#include "../../core/worldplaces.c"
#include <assert.h>

static int g_fail = 0;
static void ok(int c, const char *w) {
  printf("%s  %s\n", c ? "  ok  " : "FAIL  ", w);
  if (!c) g_fail++;
}

static void town(db_handle *db, const char *id, const char *name, double lat, double lon,
                 const char *cc, const char *a1, long pop, const char *fc,
                 const char *country, const char *region) {
  char sql[2048];
  snprintf(sql, sizeof sql,
    "INSERT INTO intel_items(uid,source_id,title,fetched_at,record_type,lat,lon,properties)"
    " VALUES('world-geonames-places|%s','world-geonames-places','%s','2026-12-09T00:00:00Z',"
    "'geonames-place',%f,%f,json_object('geonameid','%s','name','%s','asciiname','%s',"
    "'country_code','%s','admin1_code','%s','population','%ld','feature_code','%s',"
    "'country_name','%s','admin1_name','%s'))",
    id, name, lat, lon, id, name, name, cc, a1, pop, fc, country, region);
  char *e = NULL;
  if (sqlite3_exec(db->h, sql, NULL, NULL, &e) != SQLITE_OK) {
    printf("insert failed: %s\n", e ? e : "?"); sqlite3_free(e); g_fail++;
  }
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  db_handle db;
  assert(db_open(&db, NULL, NULL) == 0);
  char *e = NULL;
  assert(sqlite3_exec(db.h, "DELETE FROM intel_items", NULL, NULL, &e) == SQLITE_OK);

  printf("-- empty store\n");
  worldplaces_hit h;
  ok(worldplaces_size(&db) == 0, "nothing stored: size 0");
  ok(!worldplaces_nearest(&db, 35.69, 139.7, 50, &h), "nothing stored: no nearest (honest empty)");

  town(&db, "1850147", "Tokyo", 35.69, 139.692, "JP", "40", 9733276, "PPLC", "Japan", "Tokyo");
  town(&db, "2988507", "Paris", 48.853, 2.349, "FR", "11", 2138551, "PPLC", "France", "Ile-de-France");
  town(&db, "1852083", "Shinjuku", 35.694, 139.703, "JP", "40", 346235, "PPLX", "Japan", "Tokyo");
  town(&db, "1850144", "Shinagawa", 35.6, 139.73, "JP", "40", 380000, "PPLA2", "Japan", "Tokyo");
  town(&db, "4250542", "Springfield", 39.802, -89.644, "US", "IL", 116250, "PPLA", "United States", "Illinois");
  town(&db, "3171457", "Parma", 44.8, 10.33, "IT", "45", 175000, "PPLA2", "Italy", "Emilia-Romagna");
  town(&db, "2990440", "Nice", 43.703, 7.266, "FR", "93", 342522, "PPLA2", "France", "Provence");
  worldplaces_invalidate();

  printf("-- nearest\n");
  ok(worldplaces_size(&db) == 7, "seven towns indexed");
  ok(worldplaces_nearest(&db, 35.6905, 139.7, 50, &h) && !strcmp(h.name, "Tokyo") &&
     !strcmp(h.region, "Tokyo") && !strcmp(h.country, "Japan") && !strcmp(h.country_code, "JP") &&
     h.distance_km < 2, "Tokyo, not the nearer PPLX section Shinjuku; size weighs in");
  ok(!worldplaces_nearest(&db, 30, -40, 50, &h), "open sea: none");
  ok(!worldplaces_nearest(&db, 91, 0, 50, &h), "invalid latitude: none");

  printf("-- search\n");
  worldplaces_hit r[8];
  int n = worldplaces_search(&db, "par", 0, 0, 0, r, 8);
  ok(n >= 2 && !strcmp(r[0].name, "Paris") && !strcmp(r[0].kind, "city"),
     "'par': Paris (larger) before Parma, the city first");
  n = worldplaces_search(&db, "japan", 0, 0, 0, r, 8);
  ok(n >= 1 && !strcmp(r[0].kind, "country") && r[0].geonameid == 0,
     "a country is found, as a derived point (no geonameid)");
  n = worldplaces_search(&db, "par", 1, 44.8, 10.33, r, 8);
  {
    int parma = -1, paris = -1;
    for (int i = 0; i < n; i++) {
      if (!strcmp(r[i].name, "Parma")) parma = i;
      if (!strcmp(r[i].name, "Paris") && !strcmp(r[i].kind, "city")) paris = i;
    }
    ok(parma >= 0 && r[parma].distance_km < 1 && paris >= 0 && r[paris].distance_km > 500,
       "with near: distances from the point are reported");
  }
  n = worldplaces_search(&db, "s", 0, 0, 0, r, 8);
  ok(worldplaces_search(&db, "p", 0, 0, 0, r, 8) == 0, "one character: nothing");

  printf("-- geotag\n");
  ok(worldplaces_geotag_text(&db, "Explosion reported in Paris on Tuesday", &h) && !strcmp(h.name, "Paris"),
     "a capitalised town name geotags");
  ok(!worldplaces_geotag_text(&db, "paris agreement talks", &h), "lower case is not a proper noun");
  ok(!worldplaces_geotag_text(&db, "Comparison of Parisian cafes", &h), "only whole words");
  ok(!worldplaces_geotag_text(&db, "Nice weather today", &h), "a common English word never geotags");
  ok(worldplaces_geotag_text(&db, "Tension rises in Japan", &h) && !strcmp(h.kind, "country"),
     "a country name geotags to the derived country point");
  ok(worldplaces_geotag_text(&db, "Japan: flooding in Tokyo", &h) && !strcmp(h.name, "Tokyo"),
     "the town wins over the country");

  db_close(&db);
  printf(g_fail ? "\n%d FAILED\n" : "\nall passed\n", g_fail);
  return g_fail ? 1 : 0;
}
