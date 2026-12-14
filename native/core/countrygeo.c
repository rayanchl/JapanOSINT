/* core/countrygeo.c — see countrygeo.h. */
#include "countrygeo.h"
#include "countrygeo_data.h"
#include "../third_party/cJSON.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MD 1000.0                    /* millidegrees per degree (generator) */

static const cg_country_row *row_for(const char *cc) {
  if (!cc || !cc[0]) return NULL;
  for (int i = 0; i < CG_NCOUNTRIES; i++)
    if (strcmp(CG_COUNTRIES[i].cc, cc) == 0) return &CG_COUNTRIES[i];
  return NULL;
}
const char *countrygeo_name(const char *cc) {
  const cg_country_row *r = row_for(cc); return r ? r->name : NULL;
}
const char *countrygeo_neighbours(const char *cc) {
  const cg_country_row *r = row_for(cc); return r ? r->neighbours : NULL;
}
const char *countrygeo_sovereign(const char *cc) {
  const cg_country_row *r = row_for(cc); return r ? r->sovereign : NULL;
}
int countrygeo_known(const char *cc) { return row_for(cc) != NULL; }

/* Even-odd over every ring of the country (outer rings and holes alike). */
static int inside_country(const cg_country_row *c, double x, double y) {
  if (!c->nrings) return 0;
  if (x < c->minx || x > c->maxx || y < c->miny || y > c->maxy) return 0;
  int in = 0;
  for (int r = c->ring0; r < c->ring0 + c->nrings; r++) {
    const int32_t *p = CG_PTS + 2 * CG_RINGS[r].pt0;
    int n = CG_RINGS[r].npts;
    for (int i = 0, j = n - 1; i < n; j = i++) {
      double xi = p[2 * i], yi = p[2 * i + 1], xj = p[2 * j], yj = p[2 * j + 1];
      if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi)
        in = !in;
    }
  }
  return in;
}

/* km from (lat,lon) to the nearest edge of `c`, or HUGE_VAL when the country's
 * bbox (grown by the EEZ distance) is nowhere near. Local equirectangular
 * projection around the query point; dlon wrapped across the antimeridian. */
static double dist_to_country_km(const cg_country_row *c, double lat, double lon) {
  if (!c->nrings) return HUGE_VAL;
  double coslat = cos(lat * M_PI / 180.0);
  if (coslat < 0.05) coslat = 0.05;
  double mlat = COUNTRYGEO_EEZ_KM / 110.574 + 0.01;
  double mlon = mlat / coslat;
  if (lat < c->miny / MD - mlat || lat > c->maxy / MD + mlat) return HUGE_VAL;
  int near_lon = 0;
  for (int k = -1; k <= 1 && !near_lon; k++) {
    double L = lon + 360.0 * k;
    if (L >= c->minx / MD - mlon && L <= c->maxx / MD + mlon) near_lon = 1;
  }
  if (!near_lon) return HUGE_VAL;
  const double KX = 111.320 * coslat, KY = 110.574;
  double best = HUGE_VAL;
  for (int r = c->ring0; r < c->ring0 + c->nrings; r++) {
    const int32_t *p = CG_PTS + 2 * CG_RINGS[r].pt0;
    int n = CG_RINGS[r].npts;
    for (int i = 0, j = n - 1; i < n; j = i++) {
      double ax = p[2 * j] / MD - lon, bx = p[2 * i] / MD - lon;
      if (ax > 180) ax -= 360; else if (ax < -180) ax += 360;
      if (bx > 180) bx -= 360; else if (bx < -180) bx += 360;
      if (fabs(ax - bx) > 180) continue;      /* edge straddles the wrap */
      ax *= KX; bx *= KX;
      double ay = (p[2 * j + 1] / MD - lat) * KY, by = (p[2 * i + 1] / MD - lat) * KY;
      double dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
      double t = l2 > 0 ? -(ax * dx + ay * dy) / l2 : 0;
      if (t < 0) t = 0; else if (t > 1) t = 1;
      double qx = ax + t * dx, qy = ay + t * dy;
      double d = sqrt(qx * qx + qy * qy);
      if (d < best) best = d;
    }
  }
  return best;
}

int countrygeo_at(double lat, double lon, cg_hit *out) {
  cg_hit h = { NULL, NULL, "none", 0 };
  if (!isfinite(lat) || !isfinite(lon) || lat < -90 || lat > 90) {
    if (out) *out = h;
    return 0;
  }
  while (lon > 180) lon -= 360;
  while (lon < -180) lon += 360;
  double x = lon * MD, y = lat * MD;
  for (int i = 0; i < CG_NCOUNTRIES; i++)
    if (inside_country(&CG_COUNTRIES[i], x, y)) {
      h.cc = CG_COUNTRIES[i].cc; h.name = CG_COUNTRIES[i].name;
      h.method = "inside";
      if (out) *out = h;
      return 1;
    }
  double best = HUGE_VAL; int bi = -1;
  for (int i = 0; i < CG_NCOUNTRIES; i++) {
    double d = dist_to_country_km(&CG_COUNTRIES[i], lat, lon);
    if (d < best) { best = d; bi = i; }
  }
  if (bi >= 0 && best <= COUNTRYGEO_EEZ_KM) {
    h.cc = CG_COUNTRIES[bi].cc; h.name = CG_COUNTRIES[bi].name;
    h.method = "nearest"; h.distance_km = best;
    if (out) *out = h;
    return 1;
  }
  if (out) *out = h;
  return 0;
}

static void add_csv_array(cJSON *o, const char *key, const char *csv) {
  cJSON *a = cJSON_CreateArray();
  const char *p = csv ? csv : "";
  while (*p) {
    const char *c = strchr(p, ',');
    size_t n = c ? (size_t)(c - p) : strlen(p);
    if (n > 0 && n < 8) {
      char b[8]; memcpy(b, p, n); b[n] = 0;
      cJSON_AddItemToArray(a, cJSON_CreateString(b));
    }
    if (!c) break;
    p = c + 1;
  }
  cJSON_AddItemToObject(o, key, a);
}

static const char *RULE =
  "inside a Natural Earth 1:50m country polygon; else the nearest country "
  "within 370.4 km (200 nmi, the EEZ limit); else none (high seas)";

char *countrygeo_at_json(double lat, double lon) {
  if (!isfinite(lat) || !isfinite(lon) || lat < -90 || lat > 90 ||
      lon < -540 || lon > 540) return NULL;
  cg_hit h;
  countrygeo_at(lat, lon, &h);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "lat", lat);
  cJSON_AddNumberToObject(o, "lon", lon);
  cJSON_AddItemToObject(o, "country", h.cc ? cJSON_CreateString(h.cc) : cJSON_CreateNull());
  cJSON_AddItemToObject(o, "name", h.name ? cJSON_CreateString(h.name) : cJSON_CreateNull());
  cJSON_AddStringToObject(o, "method", h.method);
  if (h.cc) cJSON_AddNumberToObject(o, "distance_km", round(h.distance_km * 10) / 10);
  else cJSON_AddNullToObject(o, "distance_km");
  const char *nb = h.cc ? countrygeo_neighbours(h.cc) : "";
  add_csv_array(o, "neighbours", nb);
  /* scope = country, its neighbours, and its own sovereign (a point in Guam
   * also scopes United States layers). */
  cJSON *scope = cJSON_CreateArray();
  if (h.cc) {
    cJSON_AddItemToArray(scope, cJSON_CreateString(h.cc));
    cJSON *n = cJSON_GetObjectItem(o, "neighbours"), *it;
    cJSON_ArrayForEach(it, n) cJSON_AddItemToArray(scope, cJSON_CreateString(it->valuestring));
    const char *sv = countrygeo_sovereign(h.cc);
    if (sv && sv[0]) {
      int have = 0;
      cJSON_ArrayForEach(it, scope) if (!strcmp(it->valuestring, sv)) have = 1;
      if (!have) cJSON_AddItemToArray(scope, cJSON_CreateString(sv));
    }
  }
  cJSON_AddItemToObject(o, "scope", scope);
  cJSON_AddStringToObject(o, "rule", RULE);
  char *js = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return js;
}

char *countrygeo_table_json(void) {
  cJSON *a = cJSON_CreateArray();
  for (int i = 0; i < CG_NCOUNTRIES; i++) {
    const cg_country_row *r = &CG_COUNTRIES[i];
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "cc", r->cc);
    cJSON_AddStringToObject(o, "name", r->name);
    cJSON_AddItemToObject(o, "sovereign",
      r->sovereign[0] ? cJSON_CreateString(r->sovereign) : cJSON_CreateNull());
    cJSON_AddBoolToObject(o, "has_polygon", r->nrings > 0);
    add_csv_array(o, "neighbours", r->neighbours);
    cJSON_AddItemToArray(a, o);
  }
  char *js = cJSON_PrintUnformatted(a);
  cJSON_Delete(a);
  return js;
}

const char *countrygeo_from_a3(const char *a3) {
  if (!a3 || strlen(a3) != 3) return NULL;
  for (int i = 0; i < CG_NCOUNTRIES; i++)
    if (CG_COUNTRIES[i].a3[0] && strcmp(CG_COUNTRIES[i].a3, a3) == 0)
      return CG_COUNTRIES[i].cc;
  return NULL;
}
const char *countrygeo_canon(const char *cc) {
  const cg_country_row *r = row_for(cc); return r ? r->cc : NULL;
}

/* ── iteration, bbox and the country's own geometry ───────────────────── */

int countrygeo_count(void) { return CG_NCOUNTRIES; }
const char *countrygeo_cc_at(int i) {
  return (i >= 0 && i < CG_NCOUNTRIES) ? CG_COUNTRIES[i].cc : NULL;
}

int countrygeo_bbox(const char *cc, double *minlat, double *minlon,
                    double *maxlat, double *maxlon) {
  const cg_country_row *r = row_for(cc);
  if (!r || !r->nrings) return 0;
  if (minlat) *minlat = r->miny / MD;
  if (minlon) *minlon = r->minx / MD;
  if (maxlat) *maxlat = r->maxy / MD;
  if (maxlon) *maxlon = r->maxx / MD;
  return 1;
}

/* Is vertex (x,y) of one ring inside ring `r` (even-odd on that ring alone)? */
static int in_ring(int r, double x, double y) {
  const int32_t *p = CG_PTS + 2 * CG_RINGS[r].pt0;
  int n = CG_RINGS[r].npts, in = 0;
  for (int i = 0, j = n - 1; i < n; j = i++) {
    double xi = p[2 * i], yi = p[2 * i + 1], xj = p[2 * j], yj = p[2 * j + 1];
    if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) in = !in;
  }
  return in;
}

static double ring_bbox_area(int r) {
  const int32_t *p = CG_PTS + 2 * CG_RINGS[r].pt0;
  int n = CG_RINGS[r].npts;
  double mnx = 1e18, mny = 1e18, mxx = -1e18, mxy = -1e18;
  for (int i = 0; i < n; i++) {
    if (p[2 * i] < mnx) mnx = p[2 * i];
    if (p[2 * i] > mxx) mxx = p[2 * i];
    if (p[2 * i + 1] < mny) mny = p[2 * i + 1];
    if (p[2 * i + 1] > mxy) mxy = p[2 * i + 1];
  }
  return (mxx - mnx) * (mxy - mny);
}

static cJSON *ring_coords(int r) {
  const int32_t *p = CG_PTS + 2 * CG_RINGS[r].pt0;
  int n = CG_RINGS[r].npts;
  cJSON *a = cJSON_CreateArray();
  for (int i = 0; i <= n; i++) {               /* close the ring: GeoJSON wants it */
    int k = i % n;
    cJSON *pt = cJSON_CreateArray();
    cJSON_AddItemToArray(pt, cJSON_CreateNumber(p[2 * k] / MD));
    cJSON_AddItemToArray(pt, cJSON_CreateNumber(p[2 * k + 1] / MD));
    cJSON_AddItemToArray(a, pt);
  }
  return a;
}

/* The generator stores a country's rings flat (outer rings and holes alike,
 * which is all the even-odd test needs). GeoJSON needs them grouped, so the
 * nesting is recovered from the rings themselves: a ring's depth is how many
 * of the country's other rings contain its first vertex; even depth = an
 * outer ring (a Polygon of the MultiPolygon), odd = a hole, attached to the
 * smallest containing ring one level up. No vertex is moved or added except
 * the closing one. */
char *countrygeo_geometry_json(const char *cc) {
  const cg_country_row *c = row_for(cc);
  if (!c || !c->nrings) return NULL;
  int nr = c->nrings, r0 = c->ring0;
  int *depth = calloc((size_t)nr, sizeof *depth);
  int *parent = malloc((size_t)nr * sizeof *parent);
  cJSON **poly = calloc((size_t)nr, sizeof *poly);
  if (!depth || !parent || !poly) { free(depth); free(parent); free(poly); return NULL; }
  for (int i = 0; i < nr; i++) {
    const int32_t *p = CG_PTS + 2 * CG_RINGS[r0 + i].pt0;
    double x = p[0], y = p[1];
    for (int j = 0; j < nr; j++)
      if (j != i && in_ring(r0 + j, x, y)) depth[i]++;
  }
  for (int i = 0; i < nr; i++) {
    parent[i] = -1;
    if (depth[i] % 2 == 0) continue;
    const int32_t *p = CG_PTS + 2 * CG_RINGS[r0 + i].pt0;
    double best = HUGE_VAL;
    for (int j = 0; j < nr; j++) {
      if (j == i || depth[j] != depth[i] - 1 || !in_ring(r0 + j, p[0], p[1])) continue;
      double a = ring_bbox_area(r0 + j);
      if (a < best) { best = a; parent[i] = j; }
    }
  }
  cJSON *g = cJSON_CreateObject();
  cJSON_AddStringToObject(g, "type", "MultiPolygon");
  cJSON *mp = cJSON_AddArrayToObject(g, "coordinates");
  for (int i = 0; i < nr; i++) {
    if (depth[i] % 2 != 0 && parent[i] >= 0) continue;   /* a hole, placed below */
    poly[i] = cJSON_CreateArray();
    cJSON_AddItemToArray(poly[i], ring_coords(r0 + i));
    cJSON_AddItemToArray(mp, poly[i]);
  }
  for (int i = 0; i < nr; i++)
    if (depth[i] % 2 != 0 && parent[i] >= 0 && poly[parent[i]])
      cJSON_AddItemToArray(poly[parent[i]], ring_coords(r0 + i));
  free(depth); free(parent); free(poly);
  char *js = cJSON_PrintUnformatted(g);
  cJSON_Delete(g);
  return js;
}
