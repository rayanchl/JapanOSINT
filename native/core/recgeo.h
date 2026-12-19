/* core/recgeo.h — the point a record ALREADY CARRIES in its own geometry, in
 * the CRS the request declared.
 *
 * The 2026-12-09 coverage audit counted rows "with an address but no
 * coordinates"; reading them back showed many are ArcGIS features fetched with
 * `returnGeometry=true&outSR=4326` (or `returnCentroid=true`) whose point sits
 * in `geometry.x/.y` / `centroid.x/.y`, and WFS features with a GeoJSON
 * `geometry.type: Point`. hpengine's hp_auto_geo only reads lat/lon-named pairs,
 * so these never reached the map. Placing them needs no geocoder: the record
 * holds the point and the request states its reference system.
 *
 * The rules (strict; a false positive is a wrong pin):
 *   ArcGIS  the endpoint is an ArcGIS REST `/query` with `outSR=<code>` (any
 *           spelling crs_parse() reads); the record has numeric
 *           `geometry.x` + `geometry.y`, else `centroid.x` + `centroid.y`
 *           (the server's own centroid of the feature's polygon), else a
 *           ONE-point `geometry.points.0.0/.0.1` multipoint. No outSR, no
 *           point: the layer's native SR is not in the record.
 *   GeoJSON `geometry.type` is "Point" and `geometry.coordinates.0/.1` are
 *           numbers, AND the endpoint declares `srsName=`/`crs=`/`outputSRS=`.
 *           A WFS serves its NATIVE CRS when none is asked, so an undeclared
 *           GeoJSON point is not assumed to be lon/lat. An OGC URN for a
 *           geographic CRS is latitude-first (WFS 2.0) and is read that way.
 *   Then    crs_to_wgs84(); refused if the CRS is unsupported, the result is
 *           out of range, or the point is (0,0).
 *
 * Lines and polygons without a server centroid: recgeo_shape_point() below
 * (2026-12-11) reduces the record's OWN shape, under the same declared-CRS
 * rules, to a point computed from that geometry and says which kind of point
 * it is (`precision`), because a representative point is a choice made here,
 * not a reading. */
#ifndef JO_RECGEO_H
#define JO_RECGEO_H
#include "../third_party/cJSON.h"
#include <stddef.h>

typedef struct {
  double lat, lon;
  int epsg;                 /* the declared CRS the values were in */
  char fields[160];         /* "geometry.x,geometry.y"                */
  char basis[96];           /* "outSR=4326 in the request URL"        */
  /* Empty for a point the record carries. For recgeo_shape_point():
   * "polygon-centroid" (the area-weighted centroid of the largest ring, used
   * only when it lies inside the shape), "polygon-label-point" (the midpoint
   * of the widest interior span on the horizontal through that centroid,
   * inside by construction, holes respected) or "line-midpoint" (the point
   * half-way along the longest part, by length). */
  char precision[24];
} recgeo_hit;

/* `flat` is a record's FLATTENED properties (hpengine shape: dotted keys).
 * `endpoint` is the request URL the record came from (hpengine stores it as
 * properties.endpoint). Returns 1 and fills `out` when the record carries a
 * point in a declared, supported CRS. */
int recgeo_point(const cJSON *flat, const char *endpoint, recgeo_hit *out);

/* A line or polygon the record carries (ArcGIS `geometry.rings` /
 * `geometry.paths`; GeoJSON Polygon / MultiPolygon / LineString /
 * MultiLineString), in a CRS the request declares exactly as recgeo_point()
 * requires, reduced to ONE representative point of that geometry (see
 * `precision`). Refused (0) when the CRS is undeclared or unsupported, when
 * hpengine stamped the record as cut while flattening (`_array_truncated`,
 * `_fields_dropped`: a partial ring gives a wrong point), when a vertex does
 * not convert, when the shape spans more than 180 degrees of longitude, or
 * when it is degenerate. */
int recgeo_shape_point(const cJSON *flat, const char *endpoint, recgeo_hit *out);

#endif
