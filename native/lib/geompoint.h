#ifndef JO_GEOMPOINT_H
#define JO_GEOMPOINT_H
#include "../third_party/cJSON.h"

/* One representative point for a GeoJSON geometry object ({type, coordinates}):
 * the point itself, the midpoint of a line's middle segment, the mean of a
 * polygon's outer ring, else the bounding-box centre. Returns 1 and sets
 * *lat / *lon when the geometry yields one, 0 otherwise (no `coordinates`, a
 * GeometryCollection, or nothing numeric in it). It does not check that the
 * point is on Earth: the caller compares it with lon +-180 / lat +-90, because
 * a projected CRS served as GeoJSON is a decision about the record, not about
 * the arithmetic. */
int geo_representative_point(cJSON *geom, double *lat, double *lon);

#endif
