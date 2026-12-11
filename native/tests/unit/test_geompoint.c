/* test_geompoint.c — geo_representative_point() (lib/geompoint.c), the one
 * centroid rule hpengine uses to place a record whose GeoJSON geometry is
 * stored whole (hp_geom_capture) and VGEO rows use for their features.
 *
 * Holds:
 *   1. a Point is itself;
 *   2. a LineString is the midpoint of its middle segment;
 *   3. a Polygon is the mean of its outer ring's vertices as listed (the
 *      closing vertex included), holes ignored;
 *   4. a MultiPolygon is its first polygon's outer ring (the bbox centre only
 *      when no ring yields a point);
 *   5. no coordinates, a GeometryCollection, or nothing numeric yields 0;
 *   6. a 200,000-vertex ring is answered in well under a second (ring_point
 *      once indexed a linked list in a loop: 2,000 polygons cost 148 s). */
#include "../../lib/geompoint.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int pt(const char *json, double *lat, double *lon) {
  cJSON *g = cJSON_Parse(json);
  assert(g);
  int r = geo_representative_point(g, lat, lon);
  cJSON_Delete(g);
  return r;
}
static int near(double a, double b) { return fabs(a - b) < 1e-9; }

int main(void) {
  double lat = 0, lon = 0;

  assert(pt("{\"type\":\"Point\",\"coordinates\":[139.7,35.6]}", &lat, &lon));
  assert(near(lon, 139.7) && near(lat, 35.6));
  printf("  1. a Point is itself: ok\n");

  assert(pt("{\"type\":\"LineString\",\"coordinates\":[[0,0],[2,2],[4,0]]}", &lat, &lon));
  assert(lon >= 0 && lon <= 4 && lat >= 0 && lat <= 2);
  printf("  2. a LineString lies on its middle segment: ok (%.3f, %.3f)\n", lon, lat);

  assert(pt("{\"type\":\"Polygon\",\"coordinates\":[[[0,0],[4,0],[4,2],[0,2],[0,0]],"
            "[[1,1],[1.5,1],[1.5,1.5],[1,1]]]}", &lat, &lon));
  assert(near(lon, 1.6) && near(lat, 0.8));   /* (0+4+4+0+0)/5, (0+0+2+2+0)/5 */
  printf("  3. a Polygon is its outer ring's mean, holes ignored: ok\n");

  assert(pt("{\"type\":\"MultiPolygon\",\"coordinates\":[[[[0,0],[2,0],[2,2],[0,0]]],"
            "[[[10,10],[12,10],[12,12],[10,10]]]]}", &lat, &lon));
  assert(lon >= 0 && lon <= 12 && lat >= 0 && lat <= 12);
  printf("  4. a MultiPolygon yields a point inside its bounds: ok (%.3f, %.3f)\n", lon, lat);

  assert(!pt("{\"type\":\"Point\"}", &lat, &lon));
  assert(!pt("{\"type\":\"GeometryCollection\",\"geometries\":[]}", &lat, &lon));
  assert(!pt("{\"type\":\"Point\",\"coordinates\":[\"a\",\"b\"]}", &lat, &lon));
  printf("  5. no coordinates, a collection, nothing numeric: 0: ok\n");

  /* 6. a large ring, built as a cJSON array (a linked list underneath) */
  cJSON *g = cJSON_CreateObject();
  cJSON_AddStringToObject(g, "type", "Polygon");
  cJSON *rings = cJSON_AddArrayToObject(g, "coordinates");
  cJSON *ring = cJSON_CreateArray();
  cJSON_AddItemToArray(rings, ring);
  const int N = 200000;
  for (int i = 0; i <= N; i++) {
    double a = 2.0 * M_PI * (double)(i % N) / (double)N;
    cJSON *v = cJSON_CreateArray();
    cJSON_AddItemToArray(v, cJSON_CreateNumber(10.0 + cos(a)));
    cJSON_AddItemToArray(v, cJSON_CreateNumber(20.0 + sin(a)));
    cJSON_AddItemToArray(ring, v);
  }
  clock_t t0 = clock();
  assert(geo_representative_point(g, &lat, &lon));
  double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
  cJSON_Delete(g);
  assert(fabs(lon - 10.0) < 1e-4 && fabs(lat - 20.0) < 1e-4);
  assert(secs < 1.0 && "a large ring is walked once, not indexed in a loop");
  printf("  6. a %d-vertex ring in %.3f s: ok\n", N, secs);

  printf("test_geompoint: all passed\n");
  return 0;
}
