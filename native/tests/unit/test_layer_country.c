/* tests/unit/test_layer_country.c — the country scope of /api/layers.
 *
 * Pins:
 *   - the point rule (core/countrygeo.h): inside a polygon; else the nearest
 *     coast within 200 nmi; else none (high seas) — never a guessed country;
 *   - the neighbour table carries the owner's Japan list
 *     (KR, KP, CN, TW, RU, PH, US via the Northern Marianas);
 *   - the decision rule (core/layer_country.h): 1% share to be listed, 8
 *     countries or 20% high seas to be global;
 *   - id prefixes are read only when declared and never from English words;
 *   - end to end on a scratch DB: rows -> layer-country-tally -> GET
 *     /api/layers serializes `countries` / `global` / `countries_basis` for a
 *     curated layer AND for a generated rt-* layer the code has never seen. */
#include "../../core/countrygeo.h"
#include "../../core/countrygeo_data.h"
#include "../../core/layer_country.h"
#include "../../core/miscapi.h"
#include "../../core/layertab.h"
#include "../../core/db.h"
#include "../../third_party/cJSON.h"
#include "../../third_party/sqlite3.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int csv_has(const char *csv, const char *cc) {
  size_t n = strlen(cc);
  for (const char *p = csv; p && *p;) {
    const char *c = strchr(p, ',');
    size_t l = c ? (size_t)(c - p) : strlen(p);
    if (l == n && !strncmp(p, cc, n)) return 1;
    p = c ? c + 1 : NULL;
  }
  return 0;
}

static void ins(sqlite3 *h, const char *uid, const char *src, const char *rt,
                double lat, double lon) {
  sqlite3_stmt *s;
  assert(sqlite3_prepare_v2(h,
    "INSERT INTO intel_items(uid,source_id,fetched_at,record_type,lat,lon)"
    " VALUES(?1,?2,'2026-12-09T00:00:00Z',?3,?4,?5)", -1, &s, NULL) == SQLITE_OK);
  sqlite3_bind_text(s, 1, uid, -1, SQLITE_STATIC);
  sqlite3_bind_text(s, 2, src, -1, SQLITE_STATIC);
  sqlite3_bind_text(s, 3, rt, -1, SQLITE_STATIC);
  sqlite3_bind_double(s, 4, lat);
  sqlite3_bind_double(s, 5, lon);
  assert(sqlite3_step(s) == SQLITE_DONE);
  sqlite3_finalize(s);
}

static cJSON *layer_by_id(cJSON *arr, const char *id) {
  cJSON *it;
  cJSON_ArrayForEach(it, arr) {
    cJSON *i = cJSON_GetObjectItem(it, "id");
    if (i && cJSON_IsString(i) && !strcmp(i->valuestring, id)) return it;
  }
  return NULL;
}

int main(void) {
  /* ── the generated tables (core/country_geo.gen.c) are well formed ── */
  assert(CG_NCOUNTRIES > 200 && CG_NRINGS > 0 && CG_NPTS > 0);
  for (int i = 0; i < CG_NCOUNTRIES; i++) {
    const cg_country_row *c = &CG_COUNTRIES[i];
    assert(c->cc && strlen(c->cc) == 2 && c->a3 && c->name && *c->name);
    assert(c->nrings >= 0 && c->ring0 >= 0 && c->ring0 + c->nrings <= CG_NRINGS);
    if (c->nrings) assert(c->minx <= c->maxx && c->miny <= c->maxy);
    for (int r = c->ring0; r < c->ring0 + c->nrings; r++)
      assert(CG_RINGS[r].npts >= 3 && CG_RINGS[r].pt0 >= 0 && CG_RINGS[r].pt0 + CG_RINGS[r].npts <= CG_NPTS);
    for (int k = 0; k < i; k++) assert(strcmp(CG_COUNTRIES[k].cc, c->cc) != 0);   /* one row per code */
  }
  /* ── the point rule ── */
  cg_hit h;
  assert(countrygeo_at(35.68, 139.76, &h) && !strcmp(h.cc, "JP") && !strcmp(h.method, "inside"));
  assert(countrygeo_at(37.57, 126.98, &h) && !strcmp(h.cc, "KR"));
  assert(countrygeo_at(48.86, 2.35, &h) && !strcmp(h.cc, "FR"));
  assert(countrygeo_at(-33.87, 151.21, &h) && !strcmp(h.cc, "AU"));
  assert(countrygeo_at(13.45, 144.78, &h) && !strcmp(h.cc, "GU"));
  /* Off Honshu's Pacific coast, ~100 km out: nearest coast, inside 200 nmi */
  assert(countrygeo_at(33.6, 138.6, &h) && !strcmp(h.cc, "JP") &&
         !strcmp(h.method, "nearest") && h.distance_km > 0 && h.distance_km <= COUNTRYGEO_EEZ_KM);
  /* Mid North Pacific: nobody's */
  assert(!countrygeo_at(30.0, -150.0, &h) && h.cc == NULL && !strcmp(h.method, "none"));
  assert(!countrygeo_at(NAN, 0, &h));
  printf("  point rule: inside / nearest within 200 nmi / none: ok\n");

  /* ── neighbours ── */
  const char *jp = countrygeo_neighbours("JP");
  assert(jp);
  const char *want[] = { "KR", "KP", "CN", "TW", "RU", "PH", "US", NULL };
  for (int i = 0; want[i]; i++) assert(csv_has(jp, want[i]));
  assert(!csv_has(jp, "JP"));
  assert(csv_has(countrygeo_neighbours("FR"), "DE"));
  assert(!strcmp(countrygeo_sovereign("GU"), "US"));
  char *aj = countrygeo_at_json(13.45, 144.78);           /* Guam scope has US */
  cJSON *ao = cJSON_Parse(aj);
  int has_us = 0; cJSON *it;
  cJSON_ArrayForEach(it, cJSON_GetObjectItem(ao, "scope")) if (!strcmp(it->valuestring, "US")) has_us = 1;
  assert(has_us);
  cJSON_Delete(ao); free(aj);
  assert(countrygeo_at_json(91, 0) == NULL);
  printf("  neighbours: Japan's owner list present, Guam scopes US: ok\n");

  /* ── the decision rule ── */
  lc_scope sc;
  lc_count one[] = { {"JP", 990}, {"US", 5}, {"", 5} };   /* US 0.5% < 1% */
  layer_country_decide(one, 3, &sc);
  assert(sc.ncountries == 1 && !strcmp(sc.countries[0], "JP") && !sc.global && sc.total == 1000);
  lc_count two[] = { {"KR", 30}, {"JP", 70}, {"JP", 0} };
  layer_country_decide(two, 3, &sc);
  assert(sc.ncountries == 2 && !strcmp(sc.countries[0], "JP") && !strcmp(sc.countries[1], "KR"));
  const char *ten[] = { "JP","US","CN","FR","DE","BR","IN","AU","ZA","MX" };
  lc_count many[10];
  for (int i = 0; i < 10; i++) { snprintf(many[i].cc, 4, "%s", ten[i]); many[i].n = 10; }
  layer_country_decide(many, 10, &sc);
  assert(sc.global && sc.ncountries == 10);
  lc_count sea[] = { {"JP", 70}, {"", 30} };              /* 30% high seas */
  layer_country_decide(sea, 2, &sc);
  assert(sc.global && sc.ncountries == 1);
  layer_country_decide(NULL, 0, &sc);
  assert(sc.ncountries == 0 && !sc.global && sc.total == 0);
  printf("  decide: 1%% share, 8-country / 20%%-sea global: ok\n");

  /* ── id prefixes ── */
  assert(!strcmp(layer_country_id_prefix("jp-safecast-x"), "JP"));
  assert(!strcmp(layer_country_id_prefix("JPN_ESTAT_X"), "JP"));
  assert(!strcmp(layer_country_id_prefix("UK_POLICE_CRIME"), "GB"));
  assert(!strcmp(layer_country_id_prefix("us-arcgishub-crime"), "US"));
  assert(layer_country_id_prefix("is-down") == NULL);
  assert(layer_country_id_prefix("in-memory") == NULL);
  assert(layer_country_id_prefix("nam-ags-nibrs") == NULL);
  assert(!strcmp(layer_country_id_prefix("JO58_AGS_US_KCGIS_X"), "US"));
  assert(!strcmp(layer_country_id_prefix("JPKEIZAI_FIN_X"), "JP"));
  assert(layer_country_id_prefix("JO64_DEGIS_8D6F2A7871") == NULL);
  assert(layer_country_id_prefix("JO65_EUODS_EE6EE5EA8C") == NULL);
  assert(layer_country_id_prefix("camera-discovery") == NULL);
  printf("  id prefixes: declared codes only, English words refused: ok\n");

  /* ── end to end ── */
  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  db_handle db;
  assert(db_open(&db, NULL, NULL) == 0);
  sqlite3_exec(db.h, "DELETE FROM intel_items WHERE source_id IN ('cam-curated-jp','lc-test-src')", NULL, NULL, NULL);
  char uid[64];
  for (int i = 0; i < 20; i++) {                            /* Tokyo cameras */
    snprintf(uid, sizeof uid, "lc-cam-%d", i);
    ins(db.h, uid, "cam-curated-jp", "camera", 35.6 + i * 0.01, 139.7);
  }
  /* an unseen record_type spread over ten countries -> rt-lc-widget, global */
  double pts[10][2] = { {35.68,139.76},{40.71,-74.0},{39.9,116.4},{48.86,2.35},
                        {52.52,13.40},{-23.55,-46.63},{28.61,77.21},{-33.87,151.21},
                        {-26.2,28.04},{19.43,-99.13} };
  for (int i = 0; i < 10; i++) {
    snprintf(uid, sizeof uid, "lc-w-%d", i);
    ins(db.h, uid, "lc-test-src", "lc widget", pts[i][0], pts[i][1]);
  }
  long cells = 0, rows = 0;
  assert(layer_country_refresh(&db, &cells, &rows) == 0);
  assert(cells >= 11 && rows >= 11);
  char *js = miscapi_list_layers(&db);
  assert(js);
  cJSON *arr = cJSON_Parse(js);
  assert(cJSON_IsArray(arr));
  /* whichever layer the resolver files cam-curated-jp under (first match) */
  const char *cam_lid = layertab_layer_for_source("cam-curated-jp");
  assert(cam_lid);
  cJSON *cam = layer_by_id(arr, cam_lid);
  assert(cam);
  cJSON *cc = cJSON_GetObjectItem(cam, "countries");
  assert(cJSON_GetArraySize(cc) == 1 && !strcmp(cJSON_GetArrayItem(cc, 0)->valuestring, "JP"));
  assert(cJSON_IsFalse(cJSON_GetObjectItem(cam, "global")));
  assert(!strcmp(cJSON_GetObjectItem(cam, "countries_basis")->valuestring, "records"));
  cJSON *w = layer_by_id(arr, "rt-lc-widget");
  assert(w && cJSON_IsTrue(cJSON_GetObjectItem(w, "global")));
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(w, "countries")) == 10);
  /* every layer carries the three keys, whatever its basis */
  cJSON_ArrayForEach(it, arr) {
    assert(cJSON_IsArray(cJSON_GetObjectItem(it, "countries")));
    assert(cJSON_IsBool(cJSON_GetObjectItem(it, "global")));
    const char *b = cJSON_GetObjectItem(it, "countries_basis")->valuestring;
    assert(!strcmp(b, "records") || !strcmp(b, "id-prefix") || !strcmp(b, "none"));
  }
  cJSON_Delete(arr); free(js);
  sqlite3_exec(db.h, "DELETE FROM intel_items WHERE source_id IN ('cam-curated-jp','lc-test-src');"
                     "DELETE FROM geo_country_tally;", NULL, NULL, NULL);
  db_close(&db);
  printf("  /api/layers: resolved JP layer, unseen global rt-* layer, keys on every layer: ok\n");
  printf("test_layer_country: ok\n");
  return 0;
}
