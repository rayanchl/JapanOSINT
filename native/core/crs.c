/* core/crs.c — see crs.h. Transverse Mercator by the Krüger n-series (the
 * formulation GSI publishes for 平面直角座標系; third order is sub-millimetre
 * inside a zone), ellipsoidal Lambert conformal conic 2SP, spherical Web
 * Mercator. No table of "close enough" CRSs: unknown means refused. */
#include "crs.h"
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define D2R (M_PI / 180.0)
#define R2D (180.0 / M_PI)

typedef struct { double a, f; } ellps;
static const ellps GRS80 = { 6378137.0, 1.0 / 298.257222101 };
static const ellps WGS84 = { 6378137.0, 1.0 / 298.257223563 };

typedef struct {
  ellps e;
  double lat0, lon0, k0, fe, fn;     /* degrees, metres */
} tm_par;

/* ── Krüger series ─────────────────────────────────────────────────────── */
typedef struct { double n, A, al[4], be[4], de[4]; } kr;

static void kr_init(const ellps *e, kr *k) {
  double n = e->f / (2 - e->f), n2 = n * n, n3 = n2 * n;
  k->n = n;
  k->A = e->a / (1 + n) * (1 + n2 / 4 + n2 * n2 / 64);
  k->al[1] = n / 2 - 2 * n2 / 3 + 5 * n3 / 16;
  k->al[2] = 13 * n2 / 48 - 3 * n3 / 5;
  k->al[3] = 61 * n3 / 240;
  k->be[1] = n / 2 - 2 * n2 / 3 + 37 * n3 / 96;
  k->be[2] = n2 / 48 + n3 / 15;
  k->be[3] = 17 * n3 / 480;
  k->de[1] = 2 * n - 2 * n2 / 3 - 2 * n3;
  k->de[2] = 7 * n2 / 3 - 8 * n3 / 5;
  k->de[3] = 56 * n3 / 15;
}

/* forward: (lat, dlon) radians -> (xi, eta) */
static void kr_fwd(const kr *k, double phi, double dl, double *xi, double *eta) {
  double c = 2 * sqrt(k->n) / (1 + k->n);
  double s = sin(phi);
  double t = sinh(atanh(s) - c * atanh(c * s));
  double xp = atan2(t, cos(dl));
  double ep = atanh(sin(dl) / sqrt(1 + t * t));
  double x = xp, y = ep;
  for (int j = 1; j <= 3; j++) {
    x += k->al[j] * sin(2 * j * xp) * cosh(2 * j * ep);
    y += k->al[j] * cos(2 * j * xp) * sinh(2 * j * ep);
  }
  *xi = x; *eta = y;
}

static int tm_inverse(const tm_par *p, double E, double N, double *lat, double *lon) {
  kr k; kr_init(&p->e, &k);
  double xi0, eta0;
  kr_fwd(&k, p->lat0 * D2R, 0, &xi0, &eta0);
  double xi = (N - p->fn) / (p->k0 * k.A) + xi0;
  double eta = (E - p->fe) / (p->k0 * k.A);
  double xp = xi, ep = eta;
  for (int j = 1; j <= 3; j++) {
    xp -= k.be[j] * sin(2 * j * xi) * cosh(2 * j * eta);
    ep -= k.be[j] * cos(2 * j * xi) * sinh(2 * j * eta);
  }
  double chi = asin(sin(xp) / cosh(ep));
  double phi = chi;
  for (int j = 1; j <= 3; j++) phi += k.de[j] * sin(2 * j * chi);
  *lat = phi * R2D;
  *lon = p->lon0 + atan2(sinh(ep), cos(xp)) * R2D;
  return 1;
}

static int tm_forward(const tm_par *p, double lat, double lon, double *E, double *N) {
  kr k; kr_init(&p->e, &k);
  double xi0, eta0, xi, eta;
  kr_fwd(&k, p->lat0 * D2R, 0, &xi0, &eta0);
  kr_fwd(&k, lat * D2R, (lon - p->lon0) * D2R, &xi, &eta);
  *N = p->fn + p->k0 * k.A * (xi - xi0);
  *E = p->fe + p->k0 * k.A * eta;
  return 1;
}

/* ── Japan plane rectangular zones (GSI 告示, origin in degrees-minutes) ── */
static const double JP_ORIGIN[20][2] = {
  { 0, 0 },
  { 33, 129 + 30 / 60.0 }, { 33, 131 }, { 36, 132 + 10 / 60.0 },
  { 33, 133 + 30 / 60.0 }, { 36, 134 + 20 / 60.0 }, { 36, 136 },
  { 36, 137 + 10 / 60.0 }, { 36, 138 + 30 / 60.0 }, { 36, 139 + 50 / 60.0 },
  { 40, 140 + 50 / 60.0 }, { 44, 140 + 15 / 60.0 }, { 44, 142 + 15 / 60.0 },
  { 44, 144 + 15 / 60.0 }, { 26, 142 }, { 26, 127 + 30 / 60.0 },
  { 26, 124 }, { 26, 131 }, { 20, 136 }, { 26, 154 } };

int crs_jgd2011_zone_epsg(int zone) {
  return (zone >= 1 && zone <= 19) ? 6668 + zone : 0;
}

static int jp_zone(int epsg) {
  if (epsg >= 6669 && epsg <= 6687) return epsg - 6668;
  if (epsg >= 2443 && epsg <= 2461) return epsg - 2442;
  return 0;
}

/* UTM: zone and hemisphere, ellipsoid. 0 when not a UTM code. */
static int utm_par(int epsg, tm_par *p) {
  int zone = 0, south = 0;
  ellps e = GRS80;
  if (epsg >= 32601 && epsg <= 32660) { zone = epsg - 32600; e = WGS84; }
  else if (epsg >= 32701 && epsg <= 32760) { zone = epsg - 32700; south = 1; e = WGS84; }
  else if (epsg >= 25828 && epsg <= 25838) zone = epsg - 25800;
  else if (epsg >= 26901 && epsg <= 26923) zone = epsg - 26900;
  else if (epsg >= 6688 && epsg <= 6692) zone = epsg - 6688 + 51;
  else if (epsg >= 3097 && epsg <= 3101) zone = epsg - 3097 + 51;
  else return 0;
  p->e = e; p->lat0 = 0; p->lon0 = -183.0 + 6.0 * zone; p->k0 = 0.9996;
  p->fe = 500000.0; p->fn = south ? 10000000.0 : 0.0;
  return 1;
}

static int is_geographic(int epsg) {
  switch (epsg) {
    case 4326: case 4258: case 4269: case 4612: case 6668: case 4283:
    case 7844: case 4617: case 4171: return 1;
  }
  return 0;
}
static int is_webmerc(int epsg) {
  return epsg == 3857 || epsg == 900913 || epsg == 102100 || epsg == 102113;
}

/* ── Lambert conformal conic 2SP (EPSG method 9802), ellipsoidal ───────── */
typedef struct { ellps e; double lat1, lat2, lat0, lon0, fe, fn; } lcc_par;

static double lcc_t(double phi, double ec) {
  double s = ec * sin(phi);
  return tan(M_PI / 4 - phi / 2) / pow((1 - s) / (1 + s), ec / 2);
}
static double lcc_m(double phi, double e2) {
  double s = sin(phi);
  return cos(phi) / sqrt(1 - e2 * s * s);
}
static int lcc_inverse(const lcc_par *p, double E, double N, double *lat, double *lon) {
  double e2 = p->e.f * (2 - p->e.f), ec = sqrt(e2);
  double p1 = p->lat1 * D2R, p2 = p->lat2 * D2R, p0 = p->lat0 * D2R;
  double m1 = lcc_m(p1, e2), m2 = lcc_m(p2, e2);
  double t1 = lcc_t(p1, ec), t2 = lcc_t(p2, ec), t0 = lcc_t(p0, ec);
  double n = (log(m1) - log(m2)) / (log(t1) - log(t2));
  double F = m1 / (n * pow(t1, n));
  double r0 = p->e.a * F * pow(t0, n);
  double dx = E - p->fe, dy = r0 - (N - p->fn);
  double r = (n > 0 ? 1 : -1) * sqrt(dx * dx + dy * dy);
  double t = pow(r / (p->e.a * F), 1 / n);
  double th = atan2(dx, dy);
  double phi = M_PI / 2 - 2 * atan(t);
  for (int i = 0; i < 12; i++) {
    double s = ec * sin(phi);
    double nx = M_PI / 2 - 2 * atan(t * pow((1 - s) / (1 + s), ec / 2));
    if (fabs(nx - phi) < 1e-12) { phi = nx; break; }
    phi = nx;
  }
  *lat = phi * R2D;
  *lon = p->lon0 + th / n * R2D;
  return 1;
}

int crs_supported(int epsg) {
  tm_par p;
  return is_geographic(epsg) || is_webmerc(epsg) || jp_zone(epsg) ||
         utm_par(epsg, &p) || epsg == 2154;
}

static int range_ok(double lat, double lon) {
  return isfinite(lat) && isfinite(lon) && fabs(lat) <= 90 && fabs(lon) <= 180;
}

int crs_to_wgs84(int epsg, double x, double y, double *lat, double *lon) {
  if (!isfinite(x) || !isfinite(y) || !lat || !lon) return 0;
  double la = NAN, lo = NAN;
  tm_par p;
  int z;
  if (is_geographic(epsg)) { la = y; lo = x; }
  else if (is_webmerc(epsg)) {
    const double R = 6378137.0;
    lo = x / R * R2D;
    la = atan(sinh(y / R)) * R2D;
  } else if ((z = jp_zone(epsg)) != 0) {
    p.e = GRS80; p.lat0 = JP_ORIGIN[z][0]; p.lon0 = JP_ORIGIN[z][1];
    p.k0 = 0.9999; p.fe = 0; p.fn = 0;
    tm_inverse(&p, x, y, &la, &lo);
  } else if (utm_par(epsg, &p)) {
    tm_inverse(&p, x, y, &la, &lo);
  } else if (epsg == 2154) {
    lcc_par l = { GRS80, 49, 44, 46.5, 3, 700000, 6600000 };
    lcc_inverse(&l, x, y, &la, &lo);
  } else return 0;
  /* wrap past the antimeridian; 180 itself (to rounding) stays 180 */
  if (lo > 180 + 1e-9) lo -= 360; else if (lo < -180 - 1e-9) lo += 360;
  if (lo > 180) lo = 180; else if (lo < -180) lo = -180;
  if (!range_ok(la, lo)) return 0;
  *lat = la; *lon = lo;
  return 1;
}

int crs_from_wgs84(int epsg, double lat, double lon, double *x, double *y) {
  int z = jp_zone(epsg);
  tm_par p;
  if (z) {
    p.e = GRS80; p.lat0 = JP_ORIGIN[z][0]; p.lon0 = JP_ORIGIN[z][1];
    p.k0 = 0.9999; p.fe = 0; p.fn = 0;
  } else if (!utm_par(epsg, &p)) return 0;
  return tm_forward(&p, lat, lon, x, y);
}

/* ── spelling -> EPSG ──────────────────────────────────────────────────── */
static void url_unescape(const char *in, char *out, size_t cap) {
  size_t o = 0;
  for (size_t i = 0; in[i] && o + 1 < cap; i++) {
    if (in[i] == '%' && isxdigit((unsigned char)in[i + 1]) &&
        isxdigit((unsigned char)in[i + 2])) {
      char h[3] = { in[i + 1], in[i + 2], 0 };
      out[o++] = (char)strtol(h, NULL, 16);
      i += 2;
    } else if (in[i] == '+') out[o++] = ' ';
    else out[o++] = in[i];
  }
  out[o] = 0;
}

int crs_parse(const char *spelling, int *latlon_axis) {
  if (latlon_axis) *latlon_axis = 0;
  if (!spelling || !*spelling) return 0;
  char s[256];
  url_unescape(spelling, s, sizeof s);
  for (char *q = s; *q; q++) *q = (char)tolower((unsigned char)*q);
  if (strstr(s, "crs84") || strstr(s, "crs:84")) return 4326;
  int urn = strstr(s, "urn:ogc:def:crs") != NULL ||
            strstr(s, "opengis.net/def/crs") != NULL;
  /* the last run of digits is the code ("epsg::6677", ".../0/2154",
   * {"wkid":102100}, "4326") — but a latestWkid must not win over wkid */
  const char *w = strstr(s, "\"wkid\"");
  const char *p = w ? w + 6 : s;
  const char *best = NULL;
  size_t bl = 0;
  for (const char *q = p; *q; ) {
    if (isdigit((unsigned char)*q)) {
      const char *st = q;
      while (isdigit((unsigned char)*q)) q++;
      best = st; bl = (size_t)(q - st);
      if (w) break;                      /* first number after "wkid" */
    } else q++;
  }
  if (!best || bl < 4 || bl > 6) return 0;
  char num[8];
  memcpy(num, best, bl); num[bl] = 0;
  int code = atoi(num);
  if (urn && latlon_axis && is_geographic(code)) *latlon_axis = 1;
  return code;
}
