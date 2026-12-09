/* tests/unit/test_c2_ipgeo_links.c — collectors/pod/c2_ipgeo_pod.c, step 4b:
 * an observed malware link (c2-observed-links) gets its LineString only when
 * ip-api has placed BOTH of its addresses, with geom_source 'ipgeo', the C2
 * end as lat/lon and an ip_geo block per end. A row with one end located, or
 * whose end ip-api could not place, stays without geometry. Offline: the
 * cache rows are inserted, no request is made (link_apply reads the cache). */
#include "../../collectors/pod/c2_ipgeo_pod.c"
#include <assert.h>
#include <math.h>

static int g_fail = 0;
static void ok(int c, const char *w) {
  printf("%s  %s\n", c ? "  ok  " : "FAIL  ", w);
  if (!c) g_fail++;
}

static void exec(db_handle *db, const char *sql) {
  char *e = NULL;
  if (sqlite3_exec(db->h, sql, NULL, NULL, &e) != SQLITE_OK) {
    printf("sql failed: %s\n  %s\n", e ? e : "?", sql); sqlite3_free(e); g_fail++;
  }
}

static void link_row(db_handle *db, const char *uid, const char *from, const char *to) {
  char sql[1024];
  snprintf(sql, sizeof sql,
    "INSERT INTO intel_items(uid,source_id,title,fetched_at,record_type,properties)"
    " VALUES('%s','c2-observed-links','x','2026-12-09T00:00:00Z','malware-observed-link',"
    " json_object('from_ip','%s','to_ip','%s','geo_status','pending'))", uid, from, to);
  exec(db, sql);
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  db_handle db;
  assert(db_open(&db, NULL, NULL) == 0);
  exec(&db, "DELETE FROM intel_items WHERE source_id='c2-observed-links'");
  exec(&db, "DELETE FROM ipgeo_cache");
  exec(&db, "INSERT INTO ipgeo_cache(ip,status,lat,lon,country_code,city,provider,fetched_at) VALUES"
            "('198.51.100.7','success',40.7,-74.0,'US','New York','ip-api.com','2026-12-09T00:00:00Z'),"
            "('203.0.113.9','success',50.1,8.6,'DE','Frankfurt','ip-api.com','2026-12-09T00:00:00Z'),"
            "('10.0.0.1','fail',NULL,NULL,NULL,NULL,'ip-api.com','2026-12-09T00:00:00Z')");
  link_row(&db, "l-both", "198.51.100.7", "203.0.113.9");
  link_row(&db, "l-one", "192.0.2.55", "203.0.113.9");      /* from not cached yet */
  link_row(&db, "l-fail", "10.0.0.1", "203.0.113.9");       /* ip-api could not place */

  ok(link_apply(&db) == 1, "exactly the row with both ends placed is drawn");
  sqlite3_stmt *s;
  assert(sqlite3_prepare_v2(db.h,
    "SELECT lat, lon, geometry, geom_source, json_extract(properties,'$.geo_status'),"
    " json_extract(properties,'$.ip_geo_from.city'), json_extract(properties,'$.ip_geo_to.city')"
    " FROM intel_items WHERE uid='l-both'", -1, &s, NULL) == SQLITE_OK);
  ok(sqlite3_step(s) == SQLITE_ROW, "the drawn row is there");
  ok(fabs(sqlite3_column_double(s, 0) - 50.1) < 1e-9 && fabs(sqlite3_column_double(s, 1) - 8.6) < 1e-9,
     "lat/lon are the C2 end");
  ok(!strcmp((const char *)sqlite3_column_text(s, 2),
             "{\"type\":\"LineString\",\"coordinates\":[[-74.000000,40.700000],[8.600000,50.100000]]}"),
     "LineString host -> C2");
  ok(!strcmp((const char *)sqlite3_column_text(s, 3), "ipgeo"), "geom_source ipgeo (kept across a refresh)");
  ok(!strcmp((const char *)sqlite3_column_text(s, 4), "both ends located"), "geo_status updated");
  ok(!strcmp((const char *)sqlite3_column_text(s, 5), "New York") &&
     !strcmp((const char *)sqlite3_column_text(s, 6), "Frankfurt"), "an ip_geo block per end");
  sqlite3_finalize(s);

  assert(sqlite3_prepare_v2(db.h,
    "SELECT COUNT(*) FROM intel_items WHERE uid IN ('l-one','l-fail') AND lat IS NULL AND geometry IS NULL",
    -1, &s, NULL) == SQLITE_OK);
  ok(sqlite3_step(s) == SQLITE_ROW && sqlite3_column_int(s, 0) == 2,
     "one end missing or unplaceable: no geometry, no point");
  sqlite3_finalize(s);
  ok(link_apply(&db) == 0, "a second pass has nothing left to draw");

  db_close(&db);
  printf("%s\n", g_fail ? "FAILED" : "all passed");
  return g_fail ? 1 : 0;
}
