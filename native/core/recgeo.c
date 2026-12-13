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
