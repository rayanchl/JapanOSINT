/* tests/unit/test_world_conflict_risk.c — the three derived world products.
 *
 * Pins:
 *   - countrygeo_geometry_json: a closed MultiPolygon from the compiled
 *     Natural Earth rings, holes nested (South Africa carries Lesotho as a
 *     hole, not as a second filled polygon);
 *   - conflict zones (core/conflict_zones.h): only QuadClass-4, city-level
 *     GDELT rows count; a cell needs min_events; touching hot cells merge;
 *     the zone states its count, window, per-source counts and method;
 *     headlines are stored news rows inside the zone's cells, never a row
 *     placed only at a country centroid; nothing outside the window counts;
 *   - country risk (core/country_risk.h): each indicator as published with
 *     its year/edition and record uid; the newest WGI year wins; no composite;
 *   - the digest (core/world_digest.h): counts only rows in the country (or
 *     its neighbours on request) and inside the window, and says how many
 *     stored records it was derived from.
 * The rows inserted here are test fixtures in a scratch DB. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../../core/countrygeo.h"
#include "../../core/conflict_zones.h"
#include "../../core/country_risk.h"
#include "../../core/world_digest.h"
#include "../../core/layertab.h"
#include "../../core/db.h"
#include "../../third_party/cJSON.h"
#include "../../third_party/sqlite3.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void ins(sqlite3 *h, const char *uid, const char *src, const char *rt,
                double lat, double lon, const char *pub, const char *props) {
  sqlite3_stmt *s;
  assert(sqlite3_prepare_v2(h,
    "INSERT OR REPLACE INTO intel_items(uid,source_id,title,fetched_at,published_at,"
    "record_type,lat,lon,properties) VALUES(?1,?2,?1,'2026-12-09T00:00:00Z',?3,?4,?5,?6,?7)",
    -1, &s, NULL) == SQLITE_OK);
  sqlite3_bind_text(s, 1, uid, -1, SQLITE_STATIC);
  sqlite3_bind_text(s, 2, src, -1, SQLITE_STATIC);
  sqlite3_bind_text(s, 3, pub, -1, SQLITE_STATIC);
  sqlite3_bind_text(s, 4, rt, -1, SQLITE_STATIC);
  if (lat > -999) { sqlite3_bind_double(s, 5, lat); sqlite3_bind_double(s, 6, lon); }
  else { sqlite3_bind_null(s, 5); sqlite3_bind_null(s, 6); }
  sqlite3_bind_text(s, 7, props, -1, SQLITE_STATIC);
  assert(sqlite3_step(s) == SQLITE_DONE);
  sqlite3_finalize(s);
}

static const char *CLEAN =
  "DELETE FROM intel_items WHERE uid LIKE 'tw-%';";

int main(void) {
  /* ── country outlines ── */
  char *g = countrygeo_geometry_json("JP");
  assert(g);
  cJSON *gj = cJSON_Parse(g);
  assert(!strcmp(cJSON_GetObjectItem(gj, "type")->valuestring, "MultiPolygon"));
  cJSON *poly0 = cJSON_GetArrayItem(cJSON_GetObjectItem(gj, "coordinates"), 0);
  cJSON *ring0 = cJSON_GetArrayItem(poly0, 0);
  int nr = cJSON_GetArraySize(ring0);
  assert(nr >= 4);
  cJSON *a = cJSON_GetArrayItem(ring0, 0), *b = cJSON_GetArrayItem(ring0, nr - 1);
  assert(cJSON_GetArrayItem(a, 0)->valuedouble == cJSON_GetArrayItem(b, 0)->valuedouble &&
         cJSON_GetArrayItem(a, 1)->valuedouble == cJSON_GetArrayItem(b, 1)->valuedouble);
  cJSON_Delete(gj); free(g);
  g = countrygeo_geometry_json("ZA");
  gj = cJSON_Parse(g);
  int holed = 0; cJSON *p;
  cJSON_ArrayForEach(p, cJSON_GetObjectItem(gj, "coordinates")) if (cJSON_GetArraySize(p) >= 2) holed = 1;
  assert(holed);
  cJSON_Delete(gj); free(g);
  assert(countrygeo_geometry_json("ZZ") == NULL);
  double la0, lo0, la1, lo1;
  assert(countrygeo_bbox("JP", &la0, &lo0, &la1, &lo1) && la0 < 35 && la1 > 35 && lo0 < 139 && lo1 > 139);
  printf("  outlines: closed rings, Lesotho nested as South Africa's hole: ok\n");

  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  db_handle db;
  assert(db_open(&db, NULL, NULL) == 0);
  sqlite3_exec(db.h, CLEAN, NULL, NULL, NULL);
  /* the news layer reads its members from layers.def; pin the one used here */
  assert(layertab_layer_for_source("bbc-world") &&
         !strcmp(layertab_layer_for_source("bbc-world"), "news-geotagged"));

  /* ── conflict zones ── */
  const char *Q4 = "{\"quad_class\":4,\"ActionGeo_Type\":\"4\"}";
  char uid[64];
  for (int i = 0; i < 6; i++) {          /* Kyiv cell (50.0-50.5, 30.5-31.0) */
    snprintf(uid, sizeof uid, "tw-k-%d", i);
    ins(db.h, uid, "gdelt-events", "gdelt-events", 50.45, 30.52, "2026-12-08T10:00:00Z", Q4);
  }
  for (int i = 0; i < 5; i++) {          /* the touching cell to the east */
    snprintf(uid, sizeof uid, "tw-e-%d", i);
    ins(db.h, uid, "gdelt-events", "gdelt-events", 50.40, 31.10, "2026-12-08T11:00:00Z", Q4);
  }
  for (int i = 0; i < 4; i++) {          /* below the threshold: no zone */
    snprintf(uid, sizeof uid, "tw-l-%d", i);
    ins(db.h, uid, "gdelt-events", "gdelt-events", 48.0, 2.0, "2026-12-08T11:00:00Z", Q4);
  }
  /* excluded: verbal cooperation, a country-centroid geocode, too old */
  ins(db.h, "tw-x-q1", "gdelt-events", "gdelt-events", 50.45, 30.52, "2026-12-08T10:00:00Z",
      "{\"quad_class\":1,\"ActionGeo_Type\":\"4\"}");
  ins(db.h, "tw-x-t1", "gdelt-events", "gdelt-events", 50.45, 30.52, "2026-12-08T10:00:00Z",
      "{\"quad_class\":4,\"ActionGeo_Type\":\"1\"}");
  ins(db.h, "tw-x-old", "gdelt-events", "gdelt-events", 50.45, 30.52, "2026-11-01T10:00:00Z", Q4);
  /* headlines: a city-placed story in the zone, a country-centroid one in it */
  ins(db.h, "tw-n-city", "bbc-world", "news", 50.45, 30.52, "2026-12-08T12:00:00Z",
      "{\"geo_precision\":\"city\"}");
  ins(db.h, "tw-n-ctry", "bbc-world", "news", 50.30, 30.60, "2026-12-08T12:00:00Z",
      "{\"geo_precision\":\"country\"}");
  cz_params cp;
  cz_params_default(&cp);
  struct tm tm = { .tm_year = 126, .tm_mon = 11, .tm_mday = 9, .tm_hour = 0 };
  cp.now = timegm(&tm);                  /* 2026-12-09T00:00:00Z */
  cz_stats cs;
  cJSON *zones = cz_build(&db, &cp, &cs);
  assert(zones);
  assert(cs.events_read == 15 && cs.by_source[0] == 15);
  assert(cs.zones == 1 && cs.hot_cells == 2);
  assert(cJSON_GetArraySize(zones) == 1);
  cJSON *zp = cJSON_GetObjectItem(cJSON_GetArrayItem(zones, 0), "properties");
  assert(cJSON_GetObjectItem(zp, "event_count")->valueint == 11);
  assert(cJSON_GetObjectItem(zp, "cell_count")->valueint == 2);
  assert(cJSON_GetObjectItem(cJSON_GetObjectItem(zp, "events_by_source"), "gdelt-events")->valueint == 11);
  assert(!strcmp(cJSON_GetObjectItem(zp, "first_event_at")->valuestring, "2026-12-08T10:00:00Z"));
  assert(!strcmp(cJSON_GetObjectItem(zp, "last_event_at")->valuestring, "2026-12-08T11:00:00Z"));
  assert(strstr(cJSON_GetObjectItem(zp, "method")->valuestring, "QuadClass 4"));
  assert(!strcmp(cJSON_GetObjectItem(zp, "country_iso2")->valuestring, "UA"));
  assert(cJSON_GetObjectItem(zp, "headline_count")->valueint == 1);
  cJSON *h0 = cJSON_GetArrayItem(cJSON_GetObjectItem(zp, "headlines"), 0);
  assert(!strcmp(cJSON_GetObjectItem(h0, "uid")->valuestring, "tw-n-city"));
  cJSON *zg = cJSON_GetObjectItem(cJSON_GetArrayItem(zones, 0), "geometry");
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(zg, "coordinates")) == 2);
  cJSON_Delete(zones);
  cp.min_events = 20;                     /* nothing qualifies: empty, not invented */
  zones = cz_build(&db, &cp, &cs);
  assert(zones && cJSON_GetArraySize(zones) == 0 && cs.events_read == 15);
  cJSON_Delete(zones);
  printf("  conflict zones: QuadClass 4 city rows, threshold, merge, headlines: ok\n");

  /* ── country risk ── */
  ins(db.h, "tw-inf-jp", "inform-risk-latest", "inform-risk-score", -1000, 0, "2026-09-02T00:00:00Z",
      "{\"Iso3\":\"JPN\",\"IndicatorId\":\"INFORM\",\"IndicatorScore\":2.0,\"country_iso2\":\"JP\","
      "\"workflow_published\":\"2026-09-02T00:00:00\",\"workflow_name\":\"INFORM Risk Mid 2026\"}");
  ins(db.h, "tw-inf-jp-old", "inform-risk-latest", "inform-risk-score", -1000, 0, "2026-03-23T00:00:00Z",
      "{\"Iso3\":\"JPN\",\"IndicatorId\":\"INFORM\",\"IndicatorScore\":2.4,\"country_iso2\":\"JP\","
      "\"workflow_published\":\"2026-03-23T00:00:00\",\"workflow_name\":\"INFORM Risk 2026\"}");
  ins(db.h, "tw-wgi-24", "wb-wgi-governance", "wgi-estimate", -1000, 0, "2024-12-31T00:00:00Z",
      "{\"indicator\":{\"id\":\"GOV_WGI_PV.EST\"},\"country_iso2\":\"JP\",\"date\":\"2024\",\"value\":1.1}");
  ins(db.h, "tw-wgi-25", "wb-wgi-governance", "wgi-estimate", -1000, 0, "2025-12-31T00:00:00Z",
      "{\"indicator\":{\"id\":\"GOV_WGI_PV.EST\"},\"country_iso2\":\"JP\",\"date\":\"2025\",\"value\":1.25}");
  ins(db.h, "tw-wgi-26", "wb-wgi-governance", "wgi-estimate", -1000, 0, "2026-12-31T00:00:00Z",
      "{\"indicator\":{\"id\":\"GOV_WGI_PV.EST\"},\"country_iso2\":\"JP\",\"date\":\"2026\",\"value\":null}");
  ins(db.h, "tw-us-jp", "us-state-travel-advisories", "travel-advisory", -1000, 0, "2026-06-01T00:00:00Z",
      "{\"level\":1,\"country_iso2\":\"JP\",\"Updated\":\"2026-06-01T00:00:00-04:00\"}");
  cr_stats rs;
  cJSON *cr = cr_build(&db, &rs);
  assert(cr);
  cJSON *jp = NULL, *f;
  cJSON_ArrayForEach(f, cr) {
    cJSON *pp = cJSON_GetObjectItem(f, "properties");
    if (!strcmp(cJSON_GetObjectItem(pp, "country_iso2")->valuestring, "JP")) jp = f;
  }
  assert(jp);
  cJSON *jpp = cJSON_GetObjectItem(jp, "properties");
  assert(cJSON_GetObjectItem(jpp, "inform_risk")->valuedouble == 2.0);
  assert(cJSON_GetObjectItem(jpp, "wgi_stability")->valuedouble == 1.25);
  assert(cJSON_GetObjectItem(jpp, "us_advisory_level")->valuedouble == 1);
  assert(cJSON_IsNull(cJSON_GetObjectItem(jpp, "composite")));
  assert(cJSON_IsNull(cJSON_GetObjectItem(jpp, "inform_hazard")));
  cJSON *ii = cJSON_GetObjectItem(cJSON_GetObjectItem(jpp, "indicators"), "inform_risk");
  assert(!strcmp(cJSON_GetObjectItem(ii, "record_uid")->valuestring, "tw-inf-jp"));
  assert(!strcmp(cJSON_GetObjectItem(ii, "as_of")->valuestring, "INFORM Risk Mid 2026"));
  cJSON *wi = cJSON_GetObjectItem(cJSON_GetObjectItem(jpp, "indicators"), "wgi_stability");
  assert(!strcmp(cJSON_GetObjectItem(wi, "as_of")->valuestring, "2025"));
  assert(!strcmp(cJSON_GetObjectItem(cJSON_GetObjectItem(jp, "geometry"), "type")->valuestring, "MultiPolygon"));
  cJSON_Delete(cr);
  printf("  country risk: as published, newest edition/year, no composite: ok\n");

  /* ── digest ── */
  ins(db.h, "tw-d-jp", "bbc-world", "news", 35.68, 139.76, "2026-12-08T20:00:00Z", "{}");
  ins(db.h, "tw-d-jp-old", "bbc-world", "news", 35.68, 139.76, "2026-12-01T20:00:00Z", "{}");
  ins(db.h, "tw-d-kr", "bbc-world", "news", 37.57, 126.98, "2026-12-08T21:00:00Z", "{}");
  int st = 0;
  char *dj = world_digest(&db, "legacy", "country=jp&window=24h", cp.now, &st);
  assert(st == 200 && dj);
  cJSON *d = cJSON_Parse(dj);
  assert(cJSON_GetObjectItem(d, "derived_from")->valueint == 1);
  assert(strstr(cJSON_GetObjectItem(d, "basis")->valuestring, "derived from 1 stored records"));
  cJSON *news = NULL, *s;
  cJSON_ArrayForEach(s, cJSON_GetObjectItem(d, "sections"))
    if (!strcmp(cJSON_GetObjectItem(s, "id")->valuestring, "news")) news = s;
  assert(news && cJSON_GetObjectItem(news, "count")->valueint == 1);
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(news, "buckets")) == 24);
  cJSON *it0 = cJSON_GetArrayItem(cJSON_GetObjectItem(news, "items"), 0);
  assert(!strcmp(cJSON_GetObjectItem(it0, "uid")->valuestring, "tw-d-jp"));
  cJSON_Delete(d); free(dj);
  dj = world_digest(&db, "legacy", "country=JP&scope=neighbours&window=24h", cp.now, &st);
  d = cJSON_Parse(dj);
  assert(st == 200 && cJSON_GetObjectItem(d, "derived_from")->valueint == 2);
  cJSON_Delete(d); free(dj);
  dj = world_digest(&db, "legacy", "country=JP&window=10d", cp.now, &st);
  d = cJSON_Parse(dj);
  assert(st == 200 && cJSON_GetObjectItem(d, "derived_from")->valueint == 2);
  assert(!strcmp(cJSON_GetObjectItem(cJSON_GetObjectItem(d, "window"), "bucket")->valuestring, "day"));
  cJSON_Delete(d); free(dj);
  dj = world_digest(&db, "legacy", "window=24h", cp.now, &st);
  assert(st == 400); free(dj);
  dj = world_digest(&db, "legacy", "country=JP&window=99d", cp.now, &st);
  assert(st == 400); free(dj);
  printf("  digest: country/neighbour scope, window, derived_from: ok\n");

  sqlite3_exec(db.h, CLEAN, NULL, NULL, NULL);
  db_close(&db);
  printf("test_world_conflict_risk: all passed\n");
  return 0;
}
