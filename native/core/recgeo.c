/* core/recgeo.c — see recgeo.h. */
#include "recgeo.h"
#include "crs.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* bounded copy; truncates on a UTF-8 boundary-agnostic byte limit, always NUL-terminates */
/* snprintf whose truncation is intended (a bounded field): the result is
 * read, which is what -Wformat-truncation asks of a deliberate cut */
__attribute__((format(printf, 3, 4)))
static void SNPF(char *d, size_t cap, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(d, cap, fmt, ap);
  va_end(ap);
}

static void scpy(char *d, size_t cap, const char *s) {
  if (!cap) return;
  size_t n = s ? strlen(s) : 0;
  if (n >= cap) n = cap - 1;
  if (n) memcpy(d, s, n);
  d[n] = 0;
}

static int num_of(const cJSON *v, double *out) {
  if (!v) return 0;
  if (cJSON_IsNumber(v)) { *out = v->valuedouble; return isfinite(*out); }
  if (!cJSON_IsString(v) || !v->valuestring) return 0;
  const char *p = v->valuestring;
  while (*p == ' ') p++;
  if (!*p) return 0;
  char *e = NULL;
  double d = strtod(p, &e);
  if (!e || e == p) return 0;
  while (*e == ' ') e++;
  if (*e) return 0;
  *out = d;
  return isfinite(d);
}

/* Value of query parameter `name` (case-insensitive) in `url`, copied raw
 * (still percent-encoded) into out. 1 when present and non-empty. */
static int url_param(const char *url, const char *name, char *out, size_t cap) {
  if (!url) return 0;
  const char *q = strchr(url, '?');
  if (!q) return 0;
  size_t nl = strlen(name);
  for (const char *p = q + 1; *p; ) {
    const char *amp = strchr(p, '&');
    size_t seg = amp ? (size_t)(amp - p) : strlen(p);
    if (seg > nl && p[nl] == '=' && !strncasecmp(p, name, nl)) {
      size_t vl = seg - nl - 1;
      if (vl == 0) return 0;
      if (vl >= cap) vl = cap - 1;
      memcpy(out, p + nl + 1, vl);
      out[vl] = 0;
      return 1;
    }
    if (!amp) break;
    p = amp + 1;
  }
  return 0;
}

static int is_arcgis_query(const char *url) {
  if (!url) return 0;
  const char *q = strchr(url, '?');
  size_t pl = q ? (size_t)(q - url) : strlen(url);
  /* .../rest/services/.../(Feature|Map)Server/<n>/query */
  char path[1024];
  if (pl >= sizeof path) pl = sizeof path - 1;
  for (size_t i = 0; i < pl; i++) path[i] = (char)tolower((unsigned char)url[i]);
  path[pl] = 0;
  return strstr(path, "/rest/services/") != NULL &&
         (strstr(path, "featureserver/") || strstr(path, "mapserver/")) &&
         pl >= 6 && !strcmp(path + pl - 6, "/query");
}

static int finish(recgeo_hit *out, int epsg, double x, double y,
                  const char *kx, const char *ky, const char *basis) {
  double la, lo;
  if (!crs_to_wgs84(epsg, x, y, &la, &lo)) return 0;
  if (la == 0 && lo == 0) return 0;
  out->lat = la; out->lon = lo; out->epsg = epsg;
  out->precision[0] = 0;                 /* the record's own point */
  SNPF(out->fields, sizeof out->fields, "%s,%s", kx, ky);
  scpy(out->basis, sizeof out->basis, basis);
  return 1;
}

int recgeo_point(const cJSON *flat, const char *endpoint, recgeo_hit *out) {
  if (!flat || !out || !endpoint || !*endpoint) return 0;
  char v[160];
  /* ArcGIS REST query with a declared output SR */
  if (is_arcgis_query(endpoint) && url_param(endpoint, "outSR", v, sizeof v)) {
    int epsg = crs_parse(v, NULL);
    if (!epsg || !crs_supported(epsg)) return 0;
    char basis[96];
    SNPF(basis, sizeof basis, "outSR=%d in the request URL", epsg);
    static const char *PAIRS[][2] = {
      { "geometry.x", "geometry.y" }, { "centroid.x", "centroid.y" } };
    for (int i = 0; i < 2; i++) {
      double x, y;
      if (num_of(cJSON_GetObjectItemCaseSensitive(flat, PAIRS[i][0]), &x) &&
          num_of(cJSON_GetObjectItemCaseSensitive(flat, PAIRS[i][1]), &y))
        return finish(out, epsg, x, y, PAIRS[i][0], PAIRS[i][1], basis);
    }
    /* a multipoint holding exactly one point */
    double x, y;
    if (num_of(cJSON_GetObjectItemCaseSensitive(flat, "geometry.points.0.0"), &x) &&
        num_of(cJSON_GetObjectItemCaseSensitive(flat, "geometry.points.0.1"), &y) &&
        !cJSON_GetObjectItemCaseSensitive(flat, "geometry.points.1.0"))
      return finish(out, epsg, x, y, "geometry.points.0.0", "geometry.points.0.1", basis);
    return 0;
  }
  /* GeoJSON Point with a declared CRS on the request */
  const cJSON *ty = cJSON_GetObjectItemCaseSensitive(flat, "geometry.type");
  if (ty && cJSON_IsString(ty) && ty->valuestring &&
      !strcmp(ty->valuestring, "Point")) {
    static const char *P[] = { "srsName", "srsname", "crs", "outputSRS", "outSR", NULL };
    int epsg = 0, latfirst = 0;
    const char *which = NULL;
    for (int i = 0; P[i] && !epsg; i++)
      if (url_param(endpoint, P[i], v, sizeof v)) { epsg = crs_parse(v, &latfirst); which = P[i]; }
    if (!epsg || !crs_supported(epsg)) return 0;
    double a, b;
    if (!num_of(cJSON_GetObjectItemCaseSensitive(flat, "geometry.coordinates.0"), &a) ||
        !num_of(cJSON_GetObjectItemCaseSensitive(flat, "geometry.coordinates.1"), &b))
      return 0;
    char basis[96];
    SNPF(basis, sizeof basis, "%s=EPSG:%d in the request URL%s", which, epsg,
             latfirst ? " (URN: latitude first)" : "");
    if (latfirst)
      return finish(out, epsg, b, a, "geometry.coordinates.1", "geometry.coordinates.0", basis);
    return finish(out, epsg, a, b, "geometry.coordinates.0", "geometry.coordinates.1", basis);
  }
  return 0;
}

/* ── recgeo_shape_point(): a line's or polygon's representative point ───── */

typedef struct { double *x, *y; int n, cap; } rg_ring;   /* x = lon, y = lat */
typedef struct { rg_ring *r; int n, cap; } rg_set;

static void rg_free(rg_set *s) {
  for (int i = 0; i < s->n; i++) { free(s->r[i].x); free(s->r[i].y); }
  free(s->r);
  memset(s, 0, sizeof *s);
}

/* Read the vertex list "<prefix>.<i>.<0|1>" (i = 0, 1, ...) into a new ring,
 * converting each vertex from `epsg` (latfirst: axis 0 is the latitude).
 * Returns the vertex count, 0 when there is none, -1 when a vertex fails to
 * convert or memory runs out. */
static int rg_read(const cJSON *flat, const char *prefix, int epsg, int latfirst, rg_set *s) {
  rg_ring rr = {0};
  for (int i = 0;; i++) {
    char ka[200], kb[200];
    SNPF(ka, sizeof ka, "%s.%d.0", prefix, i);
    SNPF(kb, sizeof kb, "%s.%d.1", prefix, i);
    double a, b;
    if (!num_of(cJSON_GetObjectItemCaseSensitive(flat, ka), &a) ||
        !num_of(cJSON_GetObjectItemCaseSensitive(flat, kb), &b)) break;
    double la, lo;
    if (!crs_to_wgs84(epsg, latfirst ? b : a, latfirst ? a : b, &la, &lo)) {
      free(rr.x); free(rr.y); return -1;
    }
    if (rr.n == rr.cap) {
      int nc = rr.cap ? rr.cap * 2 : 64;
      double *nx = realloc(rr.x, (size_t)nc * sizeof *nx);
      if (!nx) { free(rr.x); free(rr.y); return -1; }
      rr.x = nx;
      double *ny = realloc(rr.y, (size_t)nc * sizeof *ny);
      if (!ny) { free(rr.x); free(rr.y); return -1; }
      rr.y = ny; rr.cap = nc;
    }
    rr.x[rr.n] = lo; rr.y[rr.n] = la; rr.n++;
  }
  if (rr.n == 0) return 0;
  if (s->n == s->cap) {
    int nc = s->cap ? s->cap * 2 : 8;
    rg_ring *nr = realloc(s->r, (size_t)nc * sizeof *nr);
    if (!nr) { free(rr.x); free(rr.y); return -1; }
    s->r = nr; s->cap = nc;
  }
  s->r[s->n++] = rr;
  return rr.n;
}

/* Every part under "<base>.<p>" (one nesting level). -1 on a conversion
 * failure, else the number of parts read. */
static int rg_read_parts(const cJSON *flat, const char *base, int epsg, int latfirst, rg_set *s) {
  int parts = 0;
  for (int p = 0;; p++) {
    char pre[160];
    SNPF(pre, sizeof pre, "%s.%d", base, p);
    int r = rg_read(flat, pre, epsg, latfirst, s);
    if (r < 0) return -1;
    if (r == 0) break;
    parts++;
  }
  return parts;
}

/* Planar shoelace area and centroid in (lon * cos(lat0), lat): a local
 * equirectangular frame, adequate for a feature's own extent. */
static double rg_area(const rg_ring *r, double k, double *cx, double *cy) {
  double A = 0, X = 0, Y = 0;
  for (int i = 0; i < r->n; i++) {
    int j = (i + 1) % r->n;
    double xi = r->x[i] * k, yi = r->y[i], xj = r->x[j] * k, yj = r->y[j];
    double c = xi * yj - xj * yi;
    A += c; X += (xi + xj) * c; Y += (yi + yj) * c;
  }
  A /= 2;
  if (cx && cy && A != 0) { *cx = X / (6 * A) / k; *cy = Y / (6 * A); }
  return A;
}

/* Even-odd inside test over every ring of the set (outer rings, holes and
 * the parts of a multipolygon alike). */
static int rg_inside(const rg_set *s, double x, double y) {
  int in = 0;
  for (int k = 0; k < s->n; k++) {
    const rg_ring *r = &s->r[k];
    for (int i = 0, j = r->n - 1; i < r->n; j = i++)
      if (((r->y[i] > y) != (r->y[j] > y)) &&
          x < (r->x[j] - r->x[i]) * (y - r->y[i]) / (r->y[j] - r->y[i]) + r->x[i])
        in = !in;
  }
  return in;
}

static int rg_cmp(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return x < y ? -1 : x > y;
}

/* The midpoint of the widest interior span of the horizontal y = `y`
 * (even-odd over every ring). 1 and fills *ox when one exists. */
static int rg_label_x(const rg_set *s, double y, double *ox) {
  int cap = 0;
  for (int k = 0; k < s->n; k++) cap += s->r[k].n;
  double *xs = malloc((size_t)(cap ? cap : 1) * sizeof *xs);
  if (!xs) return 0;
  int nx = 0;
  for (int k = 0; k < s->n; k++) {
    const rg_ring *r = &s->r[k];
    for (int i = 0, j = r->n - 1; i < r->n; j = i++) {
      double y1 = r->y[j], y2 = r->y[i];
      if ((y1 <= y && y < y2) || (y2 <= y && y < y1))
        xs[nx++] = r->x[j] + (y - y1) * (r->x[i] - r->x[j]) / (y2 - y1);
    }
  }
  qsort(xs, (size_t)nx, sizeof *xs, rg_cmp);
  double best = -1;
  for (int i = 0; i + 1 < nx; i += 2)
    if (xs[i + 1] - xs[i] > best) { best = xs[i + 1] - xs[i]; *ox = (xs[i] + xs[i + 1]) / 2; }
  free(xs);
  return best > 0;
}

static int rg_polygon_point(const rg_set *s, recgeo_hit *out) {
  double minx = 1e9, maxx = -1e9, lat0 = 0;
  int nv = 0;
  for (int k = 0; k < s->n; k++)
    for (int i = 0; i < s->r[k].n; i++) {
      double x = s->r[k].x[i];
      if (x < minx) minx = x;
      if (x > maxx) maxx = x;
      lat0 += s->r[k].y[i]; nv++;
    }
  if (nv < 3 || maxx - minx > 180) return 0;          /* antimeridian: refuse */
  double kk = cos(lat0 / nv * M_PI / 180.0);
  if (kk < 1e-6) return 0;
  int big = -1;
  double bigA = 0, cx = 0, cy = 0;
  for (int k = 0; k < s->n; k++) {
    if (s->r[k].n < 3) continue;
    double x = 0, y = 0, A = fabs(rg_area(&s->r[k], kk, &x, &y));
    if (A > bigA) { bigA = A; big = k; cx = x; cy = y; }
  }
  if (big < 0 || bigA <= 0) return 0;
  if (rg_inside(s, cx, cy)) {
    out->lat = cy; out->lon = cx;
    scpy(out->precision, sizeof out->precision, "polygon-centroid");
    return 1;
  }
  double lx = 0;
  if (!rg_label_x(s, cy, &lx)) return 0;
  out->lat = cy; out->lon = lx;
  scpy(out->precision, sizeof out->precision, "polygon-label-point");
  return 1;
}

static double rg_seg_m(double x1, double y1, double x2, double y2) {
  double k = cos((y1 + y2) / 2 * M_PI / 180.0);
  double dx = (x2 - x1) * k * 111320.0, dy = (y2 - y1) * 110540.0;
  return sqrt(dx * dx + dy * dy);
}

static int rg_line_point(const rg_set *s, recgeo_hit *out) {
  int best = -1;
  double bestL = 0;
  for (int k = 0; k < s->n; k++) {
    const rg_ring *r = &s->r[k];
    double minx = 1e9, maxx = -1e9, L = 0;
    for (int i = 0; i < r->n; i++) {
      if (r->x[i] < minx) minx = r->x[i];
      if (r->x[i] > maxx) maxx = r->x[i];
      if (i) L += rg_seg_m(r->x[i - 1], r->y[i - 1], r->x[i], r->y[i]);
    }
    if (maxx - minx > 180) return 0;                  /* antimeridian: refuse */
    if (L > bestL) { bestL = L; best = k; }
  }
  if (best < 0 || bestL <= 0) return 0;
  const rg_ring *r = &s->r[best];
  double half = bestL / 2, run = 0;
  for (int i = 1; i < r->n; i++) {
    double d = rg_seg_m(r->x[i - 1], r->y[i - 1], r->x[i], r->y[i]);
    if (run + d >= half && d > 0) {
      double t = (half - run) / d;
      out->lon = r->x[i - 1] + t * (r->x[i] - r->x[i - 1]);
      out->lat = r->y[i - 1] + t * (r->y[i] - r->y[i - 1]);
      scpy(out->precision, sizeof out->precision, "line-midpoint");
      return 1;
    }
    run += d;
  }
  return 0;
}

int recgeo_shape_point(const cJSON *flat, const char *endpoint, recgeo_hit *out) {
  if (!flat || !out || !endpoint || !*endpoint) return 0;
  /* hpengine cut this record while flattening: the shape may be partial */
  if (cJSON_GetObjectItemCaseSensitive(flat, "_array_truncated") ||
      cJSON_GetObjectItemCaseSensitive(flat, "_fields_dropped")) return 0;
  char v[160], basis[96];
  int epsg = 0, latfirst = 0, poly = -1;
  rg_set s = {0};
  int got = 0;
  if (is_arcgis_query(endpoint) && url_param(endpoint, "outSR", v, sizeof v)) {
    epsg = crs_parse(v, NULL);
    if (!epsg || !crs_supported(epsg)) return 0;
    SNPF(basis, sizeof basis, "outSR=%d in the request URL", epsg);
    if (cJSON_GetObjectItemCaseSensitive(flat, "geometry.rings.0.0.0")) {
      poly = 1; got = rg_read_parts(flat, "geometry.rings", epsg, 0, &s);
    } else if (cJSON_GetObjectItemCaseSensitive(flat, "geometry.paths.0.0.0")) {
      poly = 0; got = rg_read_parts(flat, "geometry.paths", epsg, 0, &s);
    } else return 0;
  } else {
    const cJSON *ty = cJSON_GetObjectItemCaseSensitive(flat, "geometry.type");
    if (!ty || !cJSON_IsString(ty) || !ty->valuestring) return 0;
    const char *t = ty->valuestring;
    if (strcmp(t, "Polygon") && strcmp(t, "MultiPolygon") &&
        strcmp(t, "LineString") && strcmp(t, "MultiLineString")) return 0;
    static const char *P[] = { "srsName", "srsname", "crs", "outputSRS", "outSR", NULL };
    const char *which = NULL;
    for (int i = 0; P[i] && !epsg; i++)
      if (url_param(endpoint, P[i], v, sizeof v)) { epsg = crs_parse(v, &latfirst); which = P[i]; }
    if (!epsg || !crs_supported(epsg)) return 0;
    SNPF(basis, sizeof basis, "%s=EPSG:%d in the request URL%s", which, epsg,
         latfirst ? " (URN: latitude first)" : "");
    if (!strcmp(t, "LineString")) {
      poly = 0; got = rg_read(flat, "geometry.coordinates", epsg, latfirst, &s);
    } else if (!strcmp(t, "MultiLineString") || !strcmp(t, "Polygon")) {
      poly = t[0] == 'P';
      got = rg_read_parts(flat, "geometry.coordinates", epsg, latfirst, &s);
    } else {                                           /* MultiPolygon */
      poly = 1;
      for (int p = 0;; p++) {
        char base[64];
        SNPF(base, sizeof base, "geometry.coordinates.%d", p);
        int r = rg_read_parts(flat, base, epsg, latfirst, &s);
        if (r < 0) { got = -1; break; }
        if (r == 0) break;
        got += r;
      }
    }
  }
  int ok = 0;
  if (got > 0 && s.n > 0) ok = poly ? rg_polygon_point(&s, out) : rg_line_point(&s, out);
  rg_free(&s);
  if (!ok || (out->lat == 0 && out->lon == 0) || !isfinite(out->lat) || !isfinite(out->lon)) {
    out->precision[0] = 0;
    return 0;
  }
  out->epsg = epsg;
  SNPF(out->fields, sizeof out->fields, "%s", poly ? (is_arcgis_query(endpoint) ? "geometry.rings" : "geometry.coordinates (polygon)")
                                                   : (is_arcgis_query(endpoint) ? "geometry.paths" : "geometry.coordinates (line)"));
  scpy(out->basis, sizeof out->basis, basis);
  return 1;
}
