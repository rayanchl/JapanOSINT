/* test_near_geo.c — the ?near= bbox prefilter is a superset of the circle,
 * and `until` keeps the day it names (audit 2026-12-12).
 *
 * Holds, at the layer the route calls (nearapi_items):
 *   1. the edge of the radius: the bbox used 111,320 m a degree (equatorial)
 *      against the haversine's mean radius, so a row just inside the radius
 *      due north was cut by the prefilter;
 *   2. the antimeridian: a circle that crosses ±180 reads both sides;
 *   3. a pole: a circle that reaches it takes every longitude;
 *   4. `until=YYYY-MM-DD` includes that whole day (UTC); a full timestamp is
 *      still compared as given. */
#include "../../core/nearapi.h"
#include "../../core/intel.h"
#include "../../core/db.h"
#include "../../third_party/cJSON.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put(db_handle *db, const char *key, const char *title, double lat,
                double lon) {
  intel_sink k = intel_sink_make(db, "near-geo-test", "legacy");
  intel_item it = {0};
  it.remote_key = key; it.title = title; it.record_type = "near_test";
  it.published_at = "2026-10-03T09:30:00Z";
  it.has_geo = 1; it.lat = lat; it.lon = lon;
  assert(k.emit(&k, &it) >= 0);
  intel_sink_free(&k);
}

static db_handle g_db;
static int found(const char *center, const char *qs, const char *title) {
  char full[512];
  snprintf(full, sizeof full, "near=%s&%s", center, qs);
  int st = 0;
  char *b = nearapi_items(&g_db, "tenant-A", center, full, &st);
  assert(b && st == 200);
  int f = strstr(b, title) != NULL;
  free(b);
  return f;
}

int main(void) {
  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  assert(db_open(&g_db, NULL, NULL) == 0);

  /* 1: 9,995 m due north of (35, 139) on the haversine's sphere */
  put(&g_db, "n1", "north edge row", 35.0 + 9995.0 / (6371000.0 * 3.14159265358979 / 180.0), 139.0);
  assert(found("35,139", "radius_m=10000", "north edge row"));
  assert(!found("35,139", "radius_m=9900", "north edge row"));
  printf("  a row just inside the radius due north is found (and not past it): ok\n");

  /* 2: 2.2 km apart across the antimeridian, from both sides */
  put(&g_db, "a1", "fiji east row", -17.0, -179.99);
  put(&g_db, "a2", "fiji west row", -17.0, 179.99);
  assert(found("-17,179.99", "radius_m=5000", "fiji east row"));
  assert(found("-17,-179.99", "radius_m=5000", "fiji west row"));
  assert(!found("-17,179.99", "radius_m=1000", "fiji east row"));
  printf("  a circle across the antimeridian reads both sides: ok\n");

  /* 3: across the north pole */
  put(&g_db, "p1", "pole far side row", 89.99, 180.0);
  assert(found("89.99,0", "radius_m=5000", "pole far side row"));
  printf("  a circle that reaches a pole takes every longitude: ok\n");

  /* 4: until keeps the day it names */
  assert(found("35,139", "radius_m=10000&until=2026-10-03", "north edge row"));
  assert(!found("35,139", "radius_m=10000&until=2026-10-02", "north edge row"));
  assert(!found("35,139", "radius_m=10000&until=2026-10-03T09:00:00Z", "north edge row"));
  assert(found("35,139", "radius_m=10000&until=2026-10-03T10:00:00Z", "north edge row"));
  printf("  until=YYYY-MM-DD includes that day; a timestamp is compared as given: ok\n");

  db_close(&g_db);
  printf("test_near_geo: ok\n");
  return 0;
}
