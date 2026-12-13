/* core/worldapi.c — see worldapi.h. Ported from OSIRIS (MIT) via the stale
 * Node port: server/src/world/places/ and dossier/ modules. */
#include "worldapi.h"
#include "worldplaces.h"
#include "world_digest.h"
#include "sanctions.h"
#include "layertab.h"
#include "jo_codec.h"
#include "httpclient.h"
#include "../lib/joenv.h"
#include "../third_party/cJSON.h"
#include "../third_party/sqlite3.h"
#include "../lib/joclock.h"
#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

const char *jo_getenv(const char *name);

#define PLACES_ATTRIBUTION "Places © GeoNames (CC BY 4.0)"

static char *errj(int *st, int code, const char *msg) {
  *st = code;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "error", msg);
  char *s = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return s;
}

static char *done(cJSON *o, int *st, int code) {
  *st = code;
  char *s = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return s;
}

static int qget(const char *qs, const char *k, char *out, size_t cap) {
  int tl = 0;
  out[0] = 0;
  int r = jo_qs_get_tl(qs ? qs : "", k, out, cap, JO_QS_DECODE, &tl);
  if (tl) { out[0] = 0; return -1; }
  return r > 0 && out[0];
}

static int parse_num(const char *s, double *v) {
  if (!s || !*s) return 0;
  char *e = NULL;
  *v = strtod(s, &e);
  return e && e != s && *e == 0 && isfinite(*v);
}

static int parse_latlon(const char *s, double *lat, double *lon) {
  if (!s || !*s) return 0;
  char a[64], b[64];
  const char *c = strchr(s, ',');
  if (!c || (size_t)(c - s) >= sizeof a || strlen(c + 1) >= sizeof b) return 0;
  memcpy(a, s, (size_t)(c - s)); a[c - s] = 0;
  snprintf(b, sizeof b, "%s", c + 1);
  char *pa = a; while (*pa == ' ') pa++;
  char *pb = b; while (*pb == ' ') pb++;
  return parse_num(pa, lat) && parse_num(pb, lon) && fabs(*lat) <= 90 && fabs(*lon) <= 180;
}

static void iso_now(char *ts, size_t n) { jo_iso_now_s(ts, n); }

static cJSON *hit_json(const worldplaces_hit *h, int with_distance) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "name", h->name);
  cJSON_AddStringToObject(o, "admin1", h->region);
  cJSON_AddStringToObject(o, "country", h->country);
  cJSON_AddStringToObject(o, "countryCode", h->country_code);
  cJSON_AddNumberToObject(o, "population", (double)h->population);
  cJSON_AddNumberToObject(o, "lat", h->lat);
  cJSON_AddNumberToObject(o, "lon", h->lon);
  if (with_distance) cJSON_AddNumberToObject(o, "distance_km", h->distance_km);
  cJSON_AddStringToObject(o, "kind", h->kind);
  cJSON_AddBoolToObject(o, "capital", h->capital);
  if (h->geonameid) {
    cJSON_AddNumberToObject(o, "geonameid", (double)h->geonameid);
    cJSON_AddStringToObject(o, "feature_code", h->feature_code);
  } else {
    /* A country / region point is computed, not published: say so. */
    cJSON_AddStringToObject(o, "point_basis",
      "spherical middle of the area's GeoNames towns (derived)");
  }
  char label[400];
  if (h->region[0] && strcmp(h->region, h->name) && h->country[0] && strcmp(h->country, h->region))
    snprintf(label, sizeof label, "%s, %s, %s", h->name, h->region, h->country);
  else if (h->country[0] && strcmp(h->country, h->name))
    snprintf(label, sizeof label, "%s, %s", h->name, h->country);
  else snprintf(label, sizeof label, "%s", h->name);
  cJSON_AddStringToObject(o, "label", label);
  return o;
}

/* ── /places/nearest ────────────────────────────────────────────────────
 * { place: {name, admin1, country, countryCode, population, lat, lon,
 *           distance_km, kind, capital, geonameid, feature_code, label} | null,
 *   index_size, attribution }
 * place:null with index_size 0 means the GeoNames feed has not stored a list
 * yet (note says so) — not "open sea". */
static char *places_nearest(db_handle *db, const char *qs, int *st) {
  char a[64], b[64], m[32];
  double lat, lon, mk = 50;
  if (qget(qs, "lat", a, sizeof a) <= 0 || !parse_num(a, &lat) ||
      (qget(qs, "lon", b, sizeof b) <= 0 && qget(qs, "lng", b, sizeof b) <= 0) ||
      !parse_num(b, &lon) || fabs(lat) > 90 || fabs(lon) > 180)
    return errj(st, 400, "lat and lon are required");
  if (qget(qs, "max_km", m, sizeof m) > 0 && (!parse_num(m, &mk) || mk <= 0 || mk > 500))
    return errj(st, 400, "max_km must be in (0, 500]");
  worldplaces_hit h;
  cJSON *o = cJSON_CreateObject();
  int n = worldplaces_size(db);
  if (worldplaces_nearest(db, lat, lon, mk, &h)) cJSON_AddItemToObject(o, "place", hit_json(&h, 1));
  else cJSON_AddNullToObject(o, "place");
  cJSON_AddNumberToObject(o, "index_size", n);
  if (!n) cJSON_AddStringToObject(o, "note",
    "place index not loaded: the world-geonames-places feed has stored nothing yet");
  cJSON_AddNumberToObject(o, "max_km", mk);
  cJSON_AddStringToObject(o, "attribution", PLACES_ATTRIBUTION);
  return done(o, st, 200);
}

/* ── /places/search ─────────────────────────────────────────────────────
 * { query, results:[place…], index_size, attribution } — offline only:
 * the GeoNames index. Wikipedia/Wikidata lookups are the existing pivots. */
static char *places_search(db_handle *db, const char *qs, int *st) {
  char q[160], nr[96], lim[16];
  if (qget(qs, "q", q, sizeof q) <= 0) return errj(st, 400, "q must be at least 2 characters");
  int has_near = 0; double nlat = 0, nlon = 0;
  if (qget(qs, "near", nr, sizeof nr) > 0) {
    if (!parse_latlon(nr, &nlat, &nlon)) return errj(st, 400, "near: expected \"lat,lon\"");
    has_near = 1;
  }
  int limit = 8;
  if (qget(qs, "limit", lim, sizeof lim) > 0) limit = atoi(lim);
  if (limit < 1) limit = 1;
  if (limit > 50) limit = 50;
  worldplaces_hit hits[50];
  int n = worldplaces_search(db, q, has_near, nlat, nlon, hits, limit);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "query", q);
  cJSON *arr = cJSON_AddArrayToObject(o, "results");
  for (int i = 0; i < n; i++) cJSON_AddItemToArray(arr, hit_json(&hits[i], has_near));
  int sz = worldplaces_size(db);
  cJSON_AddNumberToObject(o, "index_size", sz);
  if (!sz) cJSON_AddStringToObject(o, "note",
    "place index not loaded: the world-geonames-places feed has stored nothing yet");
  cJSON_AddStringToObject(o, "attribution", PLACES_ATTRIBUTION);
  return done(o, st, 200);
}

/* ── Wikidata country facts (one SPARQL query, cached a day) ─────────── */

typedef struct { char cc[3]; char *json; time_t at; } wd_cache_ent;
static wd_cache_ent g_wd[300];
/* Set by tests/unit/test_worldapi.c so the offline suite never asks Wikidata. */
static int g_world_offline;
static pthread_mutex_t g_wd_mu = PTHREAD_MUTEX_INITIALIZER;

static void urlenc(const char *s, char *out, size_t cap) {
  static const char *hex = "0123456789ABCDEF";
  size_t o = 0;
  for (; *s && o + 4 < cap; s++) {
    unsigned char c = (unsigned char)*s;
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out[o++] = (char)c;
    else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
  }
  out[o] = 0;
}

static const char *bval(const cJSON *row, const char *k) {
  return cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(row, k), "value"));
}

/* Returns a malloc'd JSON object of facts, or NULL with *why set. */
static char *wikidata_country(const char *cc, const char **why) {
  if (g_world_offline) { *why = "offline"; return NULL; }
  time_t now = time(NULL);
  pthread_mutex_lock(&g_wd_mu);
  for (size_t i = 0; i < sizeof g_wd / sizeof *g_wd; i++)
    if (g_wd[i].json && !strcmp(g_wd[i].cc, cc) && now - g_wd[i].at < 86400) {
      char *r = strdup(g_wd[i].json);
      pthread_mutex_unlock(&g_wd_mu);
      return r;
    }
  pthread_mutex_unlock(&g_wd_mu);
  char q[2048];
  snprintf(q, sizeof q,
    "SELECT ?c ?cLabel ?capitalLabel ?population ?area ?hosLabel ?hogLabel ?continentLabel"
    " ?iso3 ?tld ?calling ?flag ?article"
    " (GROUP_CONCAT(DISTINCT ?langLabel;separator=\"|\") AS ?languages)"
    " (GROUP_CONCAT(DISTINCT ?curLabel;separator=\"|\") AS ?currencies) WHERE {"
    " ?c wdt:P297 \"%s\" ."
    " OPTIONAL{?c wdt:P36 ?capital} OPTIONAL{?c wdt:P1082 ?population}"
    " OPTIONAL{?c wdt:P2046 ?area} OPTIONAL{?c wdt:P35 ?hos} OPTIONAL{?c wdt:P6 ?hog}"
    " OPTIONAL{?c wdt:P30 ?continent} OPTIONAL{?c wdt:P298 ?iso3} OPTIONAL{?c wdt:P78 ?tldi."
    " ?tldi rdfs:label ?tld FILTER(lang(?tld)=\"en\")} OPTIONAL{?c wdt:P474 ?calling}"
    " OPTIONAL{?c wdt:P41 ?flag}"
    " OPTIONAL{?c wdt:P37 ?lang. ?lang rdfs:label ?langLabel FILTER(lang(?langLabel)=\"en\")}"
    " OPTIONAL{?c wdt:P38 ?cur. ?cur rdfs:label ?curLabel FILTER(lang(?curLabel)=\"en\")}"
    " OPTIONAL{?article schema:about ?c; schema:isPartOf <https://en.wikipedia.org/>}"
    " SERVICE wikibase:label { bd:serviceParam wikibase:language \"en\". } }"
    " GROUP BY ?c ?cLabel ?capitalLabel ?population ?area ?hosLabel ?hogLabel"
    " ?continentLabel ?iso3 ?tld ?calling ?flag ?article", cc);
  char enc[6144];
  urlenc(q, enc, sizeof enc);
  char url[6400];
  snprintf(url, sizeof url, "https://query.wikidata.org/sparql?format=json&query=%s", enc);
  http_client *h = http_client_new();
  http_response r = {0};
  const char *hdr[] = { "Accept: application/sparql-results+json", NULL };
  int rc = h ? http_request(h, "GET", url, hdr, NULL, 0, 8000, 0, &r) : -1;
  if (h) http_client_free(h);
  if (rc || r.status != 200 || !r.body) {
    static __thread char wbuf[96];
    if (rc) snprintf(wbuf, sizeof wbuf, "Wikidata did not answer (transport failure)");
    else snprintf(wbuf, sizeof wbuf, "Wikidata did not answer (HTTP %ld)", r.status);
    *why = wbuf;
    http_response_free(&r);
    return NULL;
  }
  cJSON *doc = cJSON_Parse(r.body);
  http_response_free(&r);
  const cJSON *rows = cJSON_GetObjectItem(cJSON_GetObjectItem(doc, "results"), "bindings");
  const cJSON *row = cJSON_GetArrayItem(rows, 0);
  if (!row) { cJSON_Delete(doc); *why = "Wikidata has no item with this ISO code"; return NULL; }
  cJSON *o = cJSON_CreateObject();
  const char *qid = bval(row, "c");
  if (qid && strrchr(qid, '/')) {
    cJSON_AddStringToObject(o, "qid", strrchr(qid, '/') + 1);
    cJSON_AddStringToObject(o, "wikidata_url", qid);
  }
#define S(k, json) do { const char *v = bval(row, k); if (v && *v) cJSON_AddStringToObject(o, json, v); } while (0)
#define N(k, json) do { const char *v = bval(row, k); if (v && *v) cJSON_AddNumberToObject(o, json, atof(v)); } while (0)
  S("cLabel", "name"); S("capitalLabel", "capital"); N("population", "population");
  N("area", "area_km2"); S("hosLabel", "head_of_state"); S("hogLabel", "head_of_government");
  S("continentLabel", "continent"); S("iso3", "iso3"); S("tld", "tld");
  S("calling", "calling_code"); S("flag", "flag_url"); S("article", "wikipedia_url");
#undef S
#undef N
  for (int k = 0; k < 2; k++) {
    const char *v = bval(row, k ? "currencies" : "languages");
    cJSON *a = cJSON_AddArrayToObject(o, k ? "currencies" : "languages");
    if (v && *v) {
      char *t = strdup(v), *save = NULL;
      for (char *w = strtok_r(t, "|", &save); w; w = strtok_r(NULL, "|", &save))
        cJSON_AddItemToArray(a, cJSON_CreateString(w));
      free(t);
    }
  }
  /* More than one current value (two populations, two heads) gives more than
   * one row; the first row is shown and the count is stated, not hidden. */
  int nrows = cJSON_GetArraySize(rows);
  if (nrows > 1) cJSON_AddNumberToObject(o, "wikidata_rows", nrows);
  cJSON_AddStringToObject(o, "attribution", "Wikidata (CC0)");
  cJSON_Delete(doc);
  char *s = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  pthread_mutex_lock(&g_wd_mu);
  size_t slot = 0; time_t oldest = now + 1;
  for (size_t i = 0; i < sizeof g_wd / sizeof *g_wd; i++) {
    if (!g_wd[i].json || !strcmp(g_wd[i].cc, cc)) { slot = i; break; }
    if (g_wd[i].at < oldest) { oldest = g_wd[i].at; slot = i; }
  }
  free(g_wd[slot].json);
  snprintf(g_wd[slot].cc, sizeof g_wd[slot].cc, "%s", cc);
  g_wd[slot].json = strdup(s); g_wd[slot].at = now;
  pthread_mutex_unlock(&g_wd_mu);
  return s;
}

/* { code, geonames:{iso, iso3, country, capital, area_sq_km, population,
 *   continent, tld, currency_code, currency_name, phone, languages,
 *   neighbours, …every countryInfo column} | null,
 *   wikidata:{qid, name, capital, population, area_km2, head_of_state,
 *   head_of_government, continent, iso3, tld, calling_code, flag_url,
 *   wikipedia_url, wikidata_url, languages[], currencies[]} | null,
 *   wikidata_error?, attribution[] } */
static cJSON *country_obj(db_handle *db, const char *cc_in) {
  char cc[3] = { (char)toupper((unsigned char)cc_in[0]), (char)toupper((unsigned char)cc_in[1]), 0 };
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "code", cc);
  cJSON *att = cJSON_CreateArray();
  char *gn = worldplaces_country_info_json(db, cc);
  cJSON *g = gn ? cJSON_Parse(gn) : NULL;
  free(gn);
  if (g) { cJSON_AddItemToObject(o, "geonames", g); cJSON_AddItemToArray(att, cJSON_CreateString(PLACES_ATTRIBUTION)); }
  else cJSON_AddNullToObject(o, "geonames");
  const char *why = NULL;
  char *wd = wikidata_country(cc, &why);
  cJSON *w = wd ? cJSON_Parse(wd) : NULL;
  free(wd);
  if (w) { cJSON_AddItemToObject(o, "wikidata", w); cJSON_AddItemToArray(att, cJSON_CreateString("Wikidata (CC0)")); }
  else { cJSON_AddNullToObject(o, "wikidata"); cJSON_AddStringToObject(o, "wikidata_error", why ? why : "failed"); }
  cJSON_AddItemToObject(o, "attribution", att);
  return o;
}

static char *places_country(db_handle *db, const char *qs, int *st) {
  char c[8];
  if (qget(qs, "code", c, sizeof c) <= 0 || strlen(c) != 2 ||
      !isalpha((unsigned char)c[0]) || !isalpha((unsigned char)c[1]))
    return errj(st, 400, "code: an ISO 3166-1 alpha-2 country code is required");
  cJSON *o = country_obj(db, c);
  if (cJSON_IsNull(cJSON_GetObjectItem(o, "geonames")) &&
      cJSON_IsNull(cJSON_GetObjectItem(o, "wikidata"))) {
    cJSON_AddStringToObject(o, "error",
      "country not found (GeoNames list not stored, Wikidata no answer)");
    return done(o, st, 404);
  }
  return done(o, st, 200);
}

/* ── /places/directions (OSRM, then Valhalla) ────────────────────────────
 * { source:"osrm"|"valhalla", mode, from:{lat,lon}, to:{lat,lon},
 *   routes:[{distance_m, duration_s,
 *            geometry:{type:"LineString", coordinates:[[lon,lat]…]},
 *            steps:[{instruction, distance_m, duration_s}]}],
 *   attempts:[{provider, status|error}], attribution }
 * The public OSRM demo only carries the car profile, so foot/bike go
 * straight to Valhalla (never a car route served as a walk). Both base URLs
 * are operator settings: WORLD_OSRM_URL, WORLD_VALHALLA_URL. */

static const char *env_or(const char *k, const char *d) {
  const char *v = jo_getenv(k);
  return (v && *v) ? v : d;
}

static int fetch(const char *method, const char *url, const char *body,
                 int operator_set, http_response *r) {
  http_client *h = http_client_new();
  if (!h) return -1;
  const char *hdr[] = { "Accept: application/json",
                        body ? "Content-Type: application/json" : NULL, NULL };
  int rc = operator_set
    ? http_request_service(h, method, url, hdr, body, body ? strlen(body) : 0, 15000, 0, r)
    : http_request(h, method, url, hdr, body, body ? strlen(body) : 0, 15000, 0, r);
  http_client_free(h);
  return rc;
}

static cJSON *decode_polyline6(const char *s) {
  cJSON *a = cJSON_CreateArray();
  long lat = 0, lon = 0;
  const char *p = s;
  while (p && *p) {
    long v[2];
    for (int k = 0; k < 2; k++) {
      long res = 0; int sh = 0, b;
      do { if (!*p) { return a; } b = *p++ - 63; res |= (long)(b & 0x1f) << sh; sh += 5; } while (b >= 0x20);
      v[k] = (res & 1) ? ~(res >> 1) : (res >> 1);
    }
    lat += v[0]; lon += v[1];
    cJSON *pt = cJSON_CreateArray();
    cJSON_AddItemToArray(pt, cJSON_CreateNumber(lon / 1e6));
    cJSON_AddItemToArray(pt, cJSON_CreateNumber(lat / 1e6));
    cJSON_AddItemToArray(a, pt);
  }
  return a;
}

static cJSON *try_osrm(double fl, double fo, double tl, double to, cJSON *attempts) {
  const char *base = env_or("WORLD_OSRM_URL", "https://router.project-osrm.org");
  int op = jo_getenv("WORLD_OSRM_URL") && *jo_getenv("WORLD_OSRM_URL");
  char url[1024];
  snprintf(url, sizeof url, "%s/route/v1/driving/%.6f,%.6f;%.6f,%.6f"
           "?overview=full&geometries=geojson&steps=true&alternatives=false",
           base, fo, fl, to, tl);
  http_response r = {0};
  int rc = fetch("GET", url, NULL, op, &r);
  cJSON *at = cJSON_CreateObject();
  cJSON_AddStringToObject(at, "provider", "osrm");
  cJSON_AddItemToArray(attempts, at);
  cJSON *doc = (!rc && r.status == 200 && r.body) ? cJSON_Parse(r.body) : NULL;
  if (rc) cJSON_AddStringToObject(at, "error", "transport failure");
  else cJSON_AddNumberToObject(at, "status", (double)r.status);
  http_response_free(&r);
  const char *code = cJSON_GetStringValue(cJSON_GetObjectItem(doc, "code"));
  if (!doc || !code || strcmp(code, "Ok")) {
    if (code) cJSON_AddStringToObject(at, "code", code);
    cJSON_Delete(doc);
    return NULL;
  }
  cJSON *routes = cJSON_CreateArray();
  const cJSON *rt;
  cJSON_ArrayForEach(rt, cJSON_GetObjectItem(doc, "routes")) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "distance_m", round(cJSON_GetNumberValue(cJSON_GetObjectItem(rt, "distance"))));
    cJSON_AddNumberToObject(o, "duration_s", round(cJSON_GetNumberValue(cJSON_GetObjectItem(rt, "duration"))));
    cJSON *g = cJSON_GetObjectItem(rt, "geometry");
    cJSON_AddItemToObject(o, "geometry", g ? cJSON_Duplicate(g, 1) : cJSON_CreateNull());
    cJSON *steps = cJSON_AddArrayToObject(o, "steps");
    const cJSON *leg, *sp;
    cJSON_ArrayForEach(leg, cJSON_GetObjectItem(rt, "legs"))
      cJSON_ArrayForEach(sp, cJSON_GetObjectItem(leg, "steps")) {
        const cJSON *m = cJSON_GetObjectItem(sp, "maneuver");
        const char *type = cJSON_GetStringValue(cJSON_GetObjectItem(m, "type"));
        const char *mod = cJSON_GetStringValue(cJSON_GetObjectItem(m, "modifier"));
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(sp, "name"));
        char ins[384];
        snprintf(ins, sizeof ins, "%s%s%s%s%s", type ? type : "continue",
                 mod ? " " : "", mod ? mod : "",
                 (name && *name) ? " onto " : "", (name && *name) ? name : "");
        cJSON *s = cJSON_CreateObject();
        cJSON_AddStringToObject(s, "instruction", ins);
        cJSON_AddNumberToObject(s, "distance_m", round(cJSON_GetNumberValue(cJSON_GetObjectItem(sp, "distance"))));
        cJSON_AddNumberToObject(s, "duration_s", round(cJSON_GetNumberValue(cJSON_GetObjectItem(sp, "duration"))));
        cJSON_AddItemToArray(steps, s);
      }
    cJSON_AddItemToArray(routes, o);
  }
  cJSON_Delete(doc);
  return routes;
}

static cJSON *try_valhalla(double fl, double fo, double tl, double to,
                           const char *costing, cJSON *attempts) {
  const char *base = env_or("WORLD_VALHALLA_URL", "https://valhalla1.openstreetmap.de");
  int op = jo_getenv("WORLD_VALHALLA_URL") && *jo_getenv("WORLD_VALHALLA_URL");
  char body[512], url[600];
  snprintf(body, sizeof body,
    "{\"locations\":[{\"lat\":%.6f,\"lon\":%.6f},{\"lat\":%.6f,\"lon\":%.6f}],"
    "\"costing\":\"%s\",\"directions_options\":{\"units\":\"kilometers\"}}",
    fl, fo, tl, to, costing);
  snprintf(url, sizeof url, "%s/route", base);
  http_response r = {0};
  int rc = fetch("POST", url, body, op, &r);
  cJSON *at = cJSON_CreateObject();
  cJSON_AddStringToObject(at, "provider", "valhalla");
  cJSON_AddItemToArray(attempts, at);
  if (rc) cJSON_AddStringToObject(at, "error", "transport failure");
  else cJSON_AddNumberToObject(at, "status", (double)r.status);
  cJSON *doc = (!rc && r.status == 200 && r.body) ? cJSON_Parse(r.body) : NULL;
  http_response_free(&r);
  const cJSON *trip = cJSON_GetObjectItem(doc, "trip");
  if (!trip) { cJSON_Delete(doc); return NULL; }
  cJSON *routes = cJSON_CreateArray();
  cJSON *o = cJSON_CreateObject();
  const cJSON *sum = cJSON_GetObjectItem(trip, "summary");
  cJSON_AddNumberToObject(o, "distance_m", round(cJSON_GetNumberValue(cJSON_GetObjectItem(sum, "length")) * 1000));
  cJSON_AddNumberToObject(o, "duration_s", round(cJSON_GetNumberValue(cJSON_GetObjectItem(sum, "time"))));
  cJSON *geom = cJSON_AddObjectToObject(o, "geometry");
  cJSON_AddStringToObject(geom, "type", "LineString");
  cJSON *coords = cJSON_AddArrayToObject(geom, "coordinates");
  cJSON *steps = cJSON_AddArrayToObject(o, "steps");
  const cJSON *leg, *m;
  cJSON_ArrayForEach(leg, cJSON_GetObjectItem(trip, "legs")) {
    cJSON *pts = decode_polyline6(cJSON_GetStringValue(cJSON_GetObjectItem(leg, "shape")));
    while (cJSON_GetArraySize(pts)) cJSON_AddItemToArray(coords, cJSON_DetachItemFromArray(pts, 0));
    cJSON_Delete(pts);
    cJSON_ArrayForEach(m, cJSON_GetObjectItem(leg, "maneuvers")) {
      cJSON *s = cJSON_CreateObject();
      const char *ins = cJSON_GetStringValue(cJSON_GetObjectItem(m, "instruction"));
      cJSON_AddStringToObject(s, "instruction", ins ? ins : "");
      cJSON_AddNumberToObject(s, "distance_m", round(cJSON_GetNumberValue(cJSON_GetObjectItem(m, "length")) * 1000));
      cJSON_AddNumberToObject(s, "duration_s", round(cJSON_GetNumberValue(cJSON_GetObjectItem(m, "time"))));
      cJSON_AddItemToArray(steps, s);
    }
  }
  cJSON_AddItemToArray(routes, o);
  cJSON_Delete(doc);
  return routes;
}

static char *places_directions(const char *qs, int *st) {
  char f[96], t[96], md[16] = "car";
  double fl, fo, tl, to;
  if (qget(qs, "from", f, sizeof f) <= 0 || !parse_latlon(f, &fl, &fo) ||
      qget(qs, "to", t, sizeof t) <= 0 || !parse_latlon(t, &tl, &to))
    return errj(st, 400, "from and to are required as \"lat,lon\"");
  qget(qs, "mode", md, sizeof md);
  const char *costing = NULL;
  if (!*md || !strcasecmp(md, "car") || !strcasecmp(md, "drive") || !strcasecmp(md, "driving")) { snprintf(md, sizeof md, "car"); costing = "auto"; }
  else if (!strcasecmp(md, "foot") || !strcasecmp(md, "walk") || !strcasecmp(md, "walking")) { snprintf(md, sizeof md, "foot"); costing = "pedestrian"; }
  else if (!strcasecmp(md, "bike") || !strcasecmp(md, "bicycle") || !strcasecmp(md, "cycling")) { snprintf(md, sizeof md, "bike"); costing = "bicycle"; }
  else return errj(st, 400, "mode must be car, foot or bike");
  cJSON *attempts = cJSON_CreateArray();
  const char *src = NULL;
  cJSON *routes = NULL;
  if (!strcmp(md, "car")) { routes = try_osrm(fl, fo, tl, to, attempts); if (routes) src = "osrm"; }
  if (!routes) { routes = try_valhalla(fl, fo, tl, to, costing, attempts); if (routes) src = "valhalla"; }
  cJSON *o = cJSON_CreateObject();
  if (!routes) {
    cJSON_AddStringToObject(o, "error", "no routing service answered");
    cJSON_AddItemToObject(o, "attempts", attempts);
    return done(o, st, 502);
  }
  cJSON_AddStringToObject(o, "source", src);
  cJSON_AddStringToObject(o, "mode", md);
  cJSON *a = cJSON_AddObjectToObject(o, "from");
  cJSON_AddNumberToObject(a, "lat", fl); cJSON_AddNumberToObject(a, "lon", fo);
  cJSON *b = cJSON_AddObjectToObject(o, "to");
  cJSON_AddNumberToObject(b, "lat", tl); cJSON_AddNumberToObject(b, "lon", to);
  cJSON_AddItemToObject(o, "routes", routes);
  cJSON_AddItemToObject(o, "attempts", attempts);
  cJSON_AddStringToObject(o, "attribution", !strcmp(src, "osrm")
    ? "Route: OSRM, map data © OpenStreetMap contributors (ODbL)"
    : "Route: Valhalla (FOSSGIS), map data © OpenStreetMap contributors (ODbL)");
  return done(o, st, 200);
}

/* ── /sanctions, /sanctions/crosscheck — shapes in core/sanctions.h ───── */

static char *sanctions_q(const char *qs, int *st) {
  char q[512], sc[32], lim[16];
  if (qget(qs, "q", q, sizeof q) < 0) return errj(st, 414, "q too long");
  qget(qs, "schema", sc, sizeof sc);
  int limit = 25;
  if (qget(qs, "limit", lim, sizeof lim) > 0) limit = atoi(lim);
  const char *err = NULL;
  cJSON *r = sanctions_search(q, sc[0] ? sc : NULL, limit, st, &err);
  if (!r) return errj(st, *st, err ? err : "failed");
  return done(r, st, 200);
}

static char *sanctions_xc(db_handle *db, const char *qs, int *st) {
  char names[4096], ms[16], srcs[64], days[8];
  if (qget(qs, "names", names, sizeof names) < 0) return errj(st, 414, "names too long");
  double min = 0.92;
  if (qget(qs, "minScore", ms, sizeof ms) > 0 && !parse_num(ms, &min))
    return errj(st, 400, "minScore must be a number in [0.75, 1]");
  if (min < 0.75) min = 0.75;
  if (min > 1) min = 1;
  qget(qs, "sources", srcs, sizeof srcs);
  int d = 7;
  if (qget(qs, "days", days, sizeof days) > 0) d = atoi(days);
  const char *err = NULL;
  cJSON *r = sanctions_crosscheck(db, names, min, srcs[0] ? srcs : NULL, d, st, &err);
  if (!r) return errj(st, *st, err ? err : "failed");
  return done(r, st, 200);
}

/* ── /dossier ───────────────────────────────────────────────────────────
 * What the engine already holds about one point — no collector is run and
 * no upstream is asked except Wikidata for the country (cached a day).
 * { coordinates:{lat,lon}, radius_km,
 *   place: <nearest place, as /places/nearest> | null,
 *   country: <as /places/country> | null,
 *   sections:[{ layer, name, data_type, modality, total, returned,
 *               items:[{uid, source_id, title, record_type, lat, lon,
 *                       distance_km, published_at, link}] }],
 *   scanned, scan_truncated, sources:[source ids], attribution:[…], generated }
 * Sections are the map layers (core/layers.def resolution, else the
 * per-record_type catch-all "rt-<slug>"), nearest first within each, ordered
 * by their nearest item. `total` counts every row in the radius; `returned`
 * is what fits per_section — the rest are a /api/intel/items?near= call
 * away, and the numbers say so. */

#define DOSSIER_SCAN_MAX 200000

typedef struct { char *uid, *src, *title, *rt, *pub, *link; double lat, lon, km; } d_item;
typedef struct { char layer[160]; d_item *v; int n, cap, total; double nearest; } d_sec;

static int item_cmp(const void *a, const void *b) {
  const d_item *x = a, *y = b;
  return (x->km > y->km) - (x->km < y->km);
}
static int sec_cmp(const void *a, const void *b) {
  const d_sec *x = a, *y = b;
  return (x->nearest > y->nearest) - (x->nearest < y->nearest);
}

static double hav_km(double la1, double lo1, double la2, double lo2) {
  double r = M_PI / 180, dla = (la2 - la1) * r, dlo = (lo2 - lo1) * r;
  double a = sin(dla / 2) * sin(dla / 2) + cos(la1 * r) * cos(la2 * r) * sin(dlo / 2) * sin(dlo / 2);
  return 6371.0088 * 2 * atan2(sqrt(a), sqrt(1 - a));
}

static char *dossier(db_handle *db, const char *tenant, const char *qs, int *st) {
  char a[64], b[64], rk[16], ps[16];
  double lat, lon, rad = 50;
  if (qget(qs, "lat", a, sizeof a) <= 0 || !parse_num(a, &lat) ||
      (qget(qs, "lon", b, sizeof b) <= 0 && qget(qs, "lng", b, sizeof b) <= 0) ||
      !parse_num(b, &lon) || fabs(lat) > 90 || fabs(lon) > 180)
    return errj(st, 400, "lat and lon are required");
  if (qget(qs, "radius_km", rk, sizeof rk) > 0 && (!parse_num(rk, &rad) || rad <= 0 || rad > 200))
    return errj(st, 400, "radius_km must be in (0, 200]");
  int per = 5;
  if (qget(qs, "per_section", ps, sizeof ps) > 0) per = atoi(ps);
  if (per < 1) per = 1;
  if (per > 50) per = 50;

  cJSON *o = cJSON_CreateObject();
  cJSON *co = cJSON_AddObjectToObject(o, "coordinates");
  cJSON_AddNumberToObject(co, "lat", round(lat * 1e5) / 1e5);
  cJSON_AddNumberToObject(co, "lon", round(lon * 1e5) / 1e5);
  cJSON_AddNumberToObject(o, "radius_km", rad);
  cJSON *att = cJSON_CreateArray();

  worldplaces_hit h;
  int have_place = worldplaces_nearest(db, lat, lon, 50, &h);
  if (have_place) {
    cJSON_AddItemToObject(o, "place", hit_json(&h, 1));
    cJSON_AddItemToArray(att, cJSON_CreateString(PLACES_ATTRIBUTION));
  } else cJSON_AddNullToObject(o, "place");
  if (have_place && h.country_code[0]) {
    cJSON *c = country_obj(db, h.country_code);
    cJSON_AddItemToObject(o, "country", c);
    if (!cJSON_IsNull(cJSON_GetObjectItem(c, "wikidata")))
      cJSON_AddItemToArray(att, cJSON_CreateString("Country facts: Wikidata (CC0)"));
  } else cJSON_AddNullToObject(o, "country");

  /* bbox prefilter on idx_intel_items_geom, haversine refine. */
  double dlat = rad / 111.0;
  double cl = cos(lat * M_PI / 180);
  double dlon = cl > 0.01 ? rad / (111.0 * cl) : 180;
  sqlite3_stmt *stmt = NULL;
  d_sec *secs = NULL; int ns = 0, scap = 0, scanned = 0, trunc = 0;
  if (db && db->h && sqlite3_prepare_v2(db->h,
      "SELECT uid, source_id, title, record_type, lat, lon, published_at, link"
      " FROM intel_items WHERE lat BETWEEN ?1 AND ?2 AND lon BETWEEN ?3 AND ?4"
      " AND tenant_id IN (?5,'legacy')", -1, &stmt, NULL) == SQLITE_OK) {
    sqlite3_bind_double(stmt, 1, lat - dlat); sqlite3_bind_double(stmt, 2, lat + dlat);
    sqlite3_bind_double(stmt, 3, dlon >= 180 ? -180 : lon - dlon);
    sqlite3_bind_double(stmt, 4, dlon >= 180 ? 180 : lon + dlon);
    sqlite3_bind_text(stmt, 5, tenant ? tenant : "legacy", -1, SQLITE_TRANSIENT);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
      if (++scanned > DOSSIER_SCAN_MAX) { trunc = 1; break; }
      double ila = sqlite3_column_double(stmt, 4), ilo = sqlite3_column_double(stmt, 5);
      double km = hav_km(lat, lon, ila, ilo);
      if (km > rad) continue;
      const char *src = (const char *)sqlite3_column_text(stmt, 1);
      const char *rt = (const char *)sqlite3_column_text(stmt, 3);
      const char *lay = src ? layertab_layer_for_source(src) : NULL;
      char key[160];
      if (lay) snprintf(key, sizeof key, "%s", lay);
      else {
        char slug[120]; layertab_rt_slug(rt ? rt : "", slug, sizeof slug);
        if (slug[0]) snprintf(key, sizeof key, "rt-%s", slug);
        else snprintf(key, sizeof key, "unassigned-geocoded");
      }
      int si = -1;
      for (int i = 0; i < ns; i++) if (!strcmp(secs[i].layer, key)) { si = i; break; }
      if (si < 0) {
        if (ns == scap) { scap = scap ? scap * 2 : 32; secs = realloc(secs, sizeof *secs * (size_t)scap); }
        si = ns++;
        memset(&secs[si], 0, sizeof secs[si]);
        snprintf(secs[si].layer, sizeof secs[si].layer, "%s", key);
        secs[si].nearest = INFINITY;
      }
      d_sec *s = &secs[si];
      s->total++;
      if (km < s->nearest) s->nearest = km;
      /* keep the `per` nearest: replace the farthest kept when nearer */
      int slot = -1;
      if (s->n < per) {
        if (s->n == s->cap) { s->cap = per; s->v = realloc(s->v, sizeof *s->v * (size_t)s->cap); }
        slot = s->n++;
      } else {
        int far = 0;
        for (int i = 1; i < s->n; i++) if (s->v[i].km > s->v[far].km) far = i;
        if (s->v[far].km > km) {
          d_item *f = &s->v[far];
          free(f->uid); free(f->src); free(f->title); free(f->rt); free(f->pub); free(f->link);
          slot = far;
        }
      }
      if (slot >= 0) {
        d_item *it = &s->v[slot];
#define DUP(i) (sqlite3_column_text(stmt, i) ? strdup((const char *)sqlite3_column_text(stmt, i)) : NULL)
        it->uid = DUP(0); it->src = DUP(1); it->title = DUP(2); it->rt = DUP(3);
        it->pub = DUP(6); it->link = DUP(7);
#undef DUP
        it->lat = ila; it->lon = ilo; it->km = km;
      }
    }
    sqlite3_finalize(stmt);
  }
  if (ns) qsort(secs, (size_t)ns, sizeof *secs, sec_cmp);
  cJSON *sa = cJSON_AddArrayToObject(o, "sections");
  cJSON *srcs = cJSON_CreateArray();
  for (int i = 0; i < ns; i++) {
    d_sec *s = &secs[i];
    if (s->n) qsort(s->v, (size_t)s->n, sizeof *s->v, item_cmp);
    cJSON *so = cJSON_CreateObject();
    cJSON_AddStringToObject(so, "layer", s->layer);
    const layer_row *lr = layertab_get(s->layer);
    if (lr) {
      cJSON_AddStringToObject(so, "name", lr->name);
      cJSON_AddStringToObject(so, "data_type", lr->data_type);
      if (lr->modality) cJSON_AddStringToObject(so, "modality", lr->modality);
      else cJSON_AddNullToObject(so, "modality");
    } else {
      cJSON_AddStringToObject(so, "name", s->layer);
      cJSON_AddNullToObject(so, "data_type");
      cJSON_AddNullToObject(so, "modality");
    }
    cJSON_AddNumberToObject(so, "total", s->total);
    cJSON_AddNumberToObject(so, "returned", s->n);
    cJSON *items = cJSON_AddArrayToObject(so, "items");
    for (int k = 0; k < s->n; k++) {
      d_item *it = &s->v[k];
      cJSON *io = cJSON_CreateObject();
      cJSON_AddStringToObject(io, "uid", it->uid ? it->uid : "");
      cJSON_AddStringToObject(io, "source_id", it->src ? it->src : "");
      if (it->title) cJSON_AddStringToObject(io, "title", it->title); else cJSON_AddNullToObject(io, "title");
      if (it->rt) cJSON_AddStringToObject(io, "record_type", it->rt); else cJSON_AddNullToObject(io, "record_type");
      cJSON_AddNumberToObject(io, "lat", it->lat);
      cJSON_AddNumberToObject(io, "lon", it->lon);
      cJSON_AddNumberToObject(io, "distance_km", round(it->km * 100) / 100);
      if (it->pub) cJSON_AddStringToObject(io, "published_at", it->pub); else cJSON_AddNullToObject(io, "published_at");
      if (it->link) cJSON_AddStringToObject(io, "link", it->link); else cJSON_AddNullToObject(io, "link");
      cJSON_AddItemToArray(items, io);
      int seen = 0;
      const cJSON *x;
      cJSON_ArrayForEach(x, srcs) if (it->src && !strcmp(x->valuestring, it->src)) seen = 1;
      if (!seen && it->src) cJSON_AddItemToArray(srcs, cJSON_CreateString(it->src));
      free(it->uid); free(it->src); free(it->title); free(it->rt); free(it->pub); free(it->link);
    }
    free(s->v);
    cJSON_AddItemToArray(sa, so);
  }
  free(secs);
  cJSON_AddNumberToObject(o, "scanned", scanned > DOSSIER_SCAN_MAX ? DOSSIER_SCAN_MAX : scanned);
  cJSON_AddBoolToObject(o, "scan_truncated", trunc);
  if (trunc) cJSON_AddStringToObject(o, "note",
    "more stored rows fall in the radius's bounding box than one dossier scans; "
    "narrow radius_km to see every row");
  cJSON_AddItemToObject(o, "sources", srcs);
  cJSON_AddItemToObject(o, "attribution", att);
  char ts[32]; iso_now(ts, sizeof ts);
  cJSON_AddStringToObject(o, "generated", ts);
  return done(o, st, 200);
}

/* ── /dossier/jma-quake ─────────────────────────────────────────────────
 * JMA's own observed station intensities for one earthquake (the quake
 * click effect). Ported from the stale Node port's dossier/jmaQuake.js
 * (itself from OSIRIS src/lib/map-click-fx.ts, MIT).
 *
 * JMA's bosai list (https://www.jma.go.jp/bosai/quake/data/list.json) names,
 * per report, the JSON file carrying every station's 震度 with coordinates
 * (Body.Intensity.Observation.Pref[].Area[].City[].IntensityStation[]). The
 * event is matched by JMA event id (14 digits) when given, else by origin
 * time (±150 s) and epicentre (≤150 km). Only reports that carry stations
 * (VXSE53/VXSE5k, 震源・震度) are candidates; the latest serial wins. List
 * cached 60 s, event files 1 h.
 *
 *   200 { event:{eid, origin_time, place, place_en, magnitude, max_intensity,
 *                lat, lon, depth_km, headline, file, url},
 *         stations:[{name, name_en, code, int, city, pref, lat, lon}],
 *         source:"jma_bosai" }
 *   200 { event:null, stations:[], reason:"not in JMA recent list",
 *         source:"jma_bosai" }
 *   400 { error:"eid or at is required" }
 *   502 { error:"JMA intensity failed", detail, event:null, stations:[] } */

#define JMA_BASE "https://www.jma.go.jp/bosai/quake/data/"

static pthread_mutex_t g_jma_mu = PTHREAD_MUTEX_INITIALIZER;
static char  *g_jma_list;  static time_t g_jma_list_at;
static struct { char file[96]; char *body; time_t at; } g_jma_ev[32];

static char *jma_get(const char *url, long *status) {
  http_client *h = http_client_new();
  http_response r = {0};
  const char *hdr[] = { "Accept: application/json", NULL };
  int rc = h ? http_request(h, "GET", url, hdr, NULL, 0, 8000, 0, &r) : -1;
  if (h) http_client_free(h);
  *status = rc ? 0 : r.status;
  if (rc || r.status != 200 || !r.body) { http_response_free(&r); return NULL; }
  char *b = r.body; r.body = NULL;
  http_response_free(&r);
  return b;
}

static char *jma_list(long *status) {
  time_t now = time(NULL);
  pthread_mutex_lock(&g_jma_mu);
  if (g_jma_list && now - g_jma_list_at < 60) {
    char *c = strdup(g_jma_list);
    pthread_mutex_unlock(&g_jma_mu);
    *status = 200;
    return c;
  }
  pthread_mutex_unlock(&g_jma_mu);
  char *b = jma_get(JMA_BASE "list.json", status);
  if (!b) return NULL;
  pthread_mutex_lock(&g_jma_mu);
  free(g_jma_list); g_jma_list = strdup(b); g_jma_list_at = now;
  pthread_mutex_unlock(&g_jma_mu);
  return b;
}

static char *jma_event(const char *file, long *status) {
  time_t now = time(NULL);
  pthread_mutex_lock(&g_jma_mu);
  for (size_t i = 0; i < sizeof g_jma_ev / sizeof *g_jma_ev; i++)
    if (g_jma_ev[i].body && !strcmp(g_jma_ev[i].file, file) && now - g_jma_ev[i].at < 3600) {
      char *c = strdup(g_jma_ev[i].body);
      pthread_mutex_unlock(&g_jma_mu);
      *status = 200;
      return c;
    }
  pthread_mutex_unlock(&g_jma_mu);
  char url[256];
  snprintf(url, sizeof url, "%s%s", JMA_BASE, file);
  char *b = jma_get(url, status);
  if (!b) return NULL;
  pthread_mutex_lock(&g_jma_mu);
  size_t slot = 0; time_t oldest = now + 1;
  for (size_t i = 0; i < sizeof g_jma_ev / sizeof *g_jma_ev; i++) {
    if (!g_jma_ev[i].body) { slot = i; break; }
    if (g_jma_ev[i].at < oldest) { oldest = g_jma_ev[i].at; slot = i; }
  }
  free(g_jma_ev[slot].body);
  snprintf(g_jma_ev[slot].file, sizeof g_jma_ev[slot].file, "%s", file);
  g_jma_ev[slot].body = strdup(b); g_jma_ev[slot].at = now;
  pthread_mutex_unlock(&g_jma_mu);
  return b;
}

/* "+32.5+130.6-10000/" -> lat, lon, depth km (metres, negative down). */
static int jma_coord(const char *s, double *lat, double *lon, double *dep, int *has_dep) {
  if (!s || (*s != '+' && *s != '-')) return 0;
  char *e = NULL;
  *lat = strtod(s, &e);
  if (!e || (*e != '+' && *e != '-')) return 0;
  const char *p = e;
  *lon = strtod(p, &e);
  if (e == p) return 0;
  *has_dep = 0;
  if (*e == '+' || *e == '-') { p = e; double d = strtod(p, &e); if (e != p) { *dep = fabs(d) / 1000; *has_dep = 1; } }
  return isfinite(*lat) && isfinite(*lon);
}

/* ISO-8601 with offset ("2026-12-08T21:15:00+09:00") -> epoch, or -1. */
static long long jma_time(const char *s) {
  if (!s) return -1;
  int Y, M, D, h, m, sec = 0;
  char tz[8] = "";
  int n = sscanf(s, "%d-%d-%dT%d:%d:%d%7s", &Y, &M, &D, &h, &m, &sec, tz);
  if (n < 5) return -1;
  struct tm tm = {0};
  tm.tm_year = Y - 1900; tm.tm_mon = M - 1; tm.tm_mday = D;
  tm.tm_hour = h; tm.tm_min = m; tm.tm_sec = sec;
  long long t = (long long)timegm(&tm);
  if (tz[0] == '+' || tz[0] == '-') {
    int th = 0, tmn = 0;
    sscanf(tz + 1, "%d:%d", &th, &tmn);
    long long off = th * 3600LL + tmn * 60LL;
    t += tz[0] == '+' ? -off : off;
  }
  return t;
}

static int jma_has_stations(const cJSON *e) {
  const char *j = cJSON_GetStringValue(cJSON_GetObjectItem(e, "json"));
  const char *ttl = cJSON_GetStringValue(cJSON_GetObjectItem(e, "ttl"));
  if (!j || !*j || strchr(j, '/') || strstr(j, "..")) return 0;
  size_t L = strlen(j);
  if (L < 6 || strcmp(j + L - 5, ".json")) return 0;
  return strstr(j, "_VXSE53_") || strstr(j, "_VXSE5k_") ||
         (ttl && strstr(ttl, "\xe9\x9c\x87\xe6\xba\x90\xe3\x83\xbb\xe9\x9c\x87\xe5\xba\xa6"));  /* 震源・震度 */
}

static const cJSON *jma_match(const cJSON *list, const char *eid, const char *at,
                              int has_ll, double qlat, double qlon) {
  const cJSON *best = NULL, *e;
  char want[16] = "";
  if (eid && strlen(eid) == 14) {
    int digits = 1; for (const char *p = eid; *p; p++) if (!isdigit((unsigned char)*p)) digits = 0;
    if (digits) snprintf(want, sizeof want, "%s", eid);
  }
  if (!want[0] && at) {
    long long t = jma_time(at);
    if (t >= 0) {
      long long bdt = -1; double bd = 0;
      cJSON_ArrayForEach(e, list) {
        if (!jma_has_stations(e)) continue;
        long long et = jma_time(cJSON_GetStringValue(cJSON_GetObjectItem(e, "at")));
        if (et < 0) continue;
        long long dt = llabs(et - t);
        if (dt > 150) continue;
        double la, lo, dp; int hd; double d = 0;
        if (has_ll && jma_coord(cJSON_GetStringValue(cJSON_GetObjectItem(e, "cod")), &la, &lo, &dp, &hd)) {
          d = hav_km(qlat, qlon, la, lo);
          if (d > 150) continue;
        }
        if (bdt < 0 || dt < bdt || (dt == bdt && d < bd)) {
          bdt = dt; bd = d;
          const char *x = cJSON_GetStringValue(cJSON_GetObjectItem(e, "eid"));
          snprintf(want, sizeof want, "%s", x ? x : "");
        }
      }
    }
  }
  if (!want[0]) return NULL;
  cJSON_ArrayForEach(e, list) {
    if (!jma_has_stations(e)) continue;
    const char *x = cJSON_GetStringValue(cJSON_GetObjectItem(e, "eid"));
    if (!x || strcmp(x, want)) continue;
    if (!best) { best = e; continue; }
    const char *s1 = cJSON_GetStringValue(cJSON_GetObjectItem(e, "ser"));
    const char *s0 = cJSON_GetStringValue(cJSON_GetObjectItem(best, "ser"));
    int a = s1 ? atoi(s1) : 0, b = s0 ? atoi(s0) : 0;
    const char *c1 = cJSON_GetStringValue(cJSON_GetObjectItem(e, "ctt"));
    const char *c0 = cJSON_GetStringValue(cJSON_GetObjectItem(best, "ctt"));
    if (a > b || (a == b && c1 && c0 && strcmp(c1, c0) > 0)) best = e;
  }
  return best;
}

/* An object, or the members of an array, as an iteration. */
#define JMA_EACH(it, node) \
  for (const cJSON *_n = (node), *it = cJSON_IsArray(_n) ? _n->child : _n; \
       it; it = cJSON_IsArray(_n) ? it->next : NULL)

static void add_str_or_null(cJSON *o, const char *k, const char *v) {
  if (v) cJSON_AddStringToObject(o, k, v); else cJSON_AddNullToObject(o, k);
}

static char *dossier_jma_quake(const char *qs, int *st) {
  char eid[32], at[64], a[64], b[64];
  qget(qs, "eid", eid, sizeof eid);
  qget(qs, "at", at, sizeof at);
  if (!eid[0] && !at[0]) return errj(st, 400, "eid or at is required");
  double qlat = 0, qlon = 0;
  int has_ll = qget(qs, "lat", a, sizeof a) > 0 && qget(qs, "lon", b, sizeof b) > 0 &&
               parse_num(a, &qlat) && parse_num(b, &qlon);
  long hs = 0;
  char *lb = jma_list(&hs);
  cJSON *list = lb ? cJSON_Parse(lb) : NULL;
  free(lb);
  if (!cJSON_IsArray(list)) {
    cJSON_Delete(list);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "error", "JMA intensity failed");
    char d[96]; snprintf(d, sizeof d, hs ? "JMA list HTTP %ld" : "JMA list: no response", hs);
    if (hs == 200) snprintf(d, sizeof d, "JMA list is not an array");
    cJSON_AddStringToObject(o, "detail", d);
    cJSON_AddNullToObject(o, "event");
    cJSON_AddArrayToObject(o, "stations");
    return done(o, st, 502);
  }
  const cJSON *ent = jma_match(list, eid[0] ? eid : NULL, at[0] ? at : NULL, has_ll, qlat, qlon);
  cJSON *o = cJSON_CreateObject();
  if (!ent) {
    cJSON_AddNullToObject(o, "event");
    cJSON_AddArrayToObject(o, "stations");
    cJSON_AddStringToObject(o, "reason", "not in JMA recent list");
    cJSON_AddStringToObject(o, "source", "jma_bosai");
    cJSON_Delete(list);
    return done(o, st, 200);
  }
  const char *file = cJSON_GetStringValue(cJSON_GetObjectItem(ent, "json"));
  char *eb = jma_event(file, &hs);
  cJSON *body = eb ? cJSON_Parse(eb) : NULL;
  free(eb);
  if (!body) {
    cJSON_AddStringToObject(o, "error", "JMA intensity failed");
    char d[96]; snprintf(d, sizeof d, "JMA event file HTTP %ld", hs);
    cJSON_AddStringToObject(o, "detail", d);
    cJSON_AddNullToObject(o, "event");
    cJSON_AddArrayToObject(o, "stations");
    cJSON_Delete(list);
    return done(o, st, 502);
  }
  const cJSON *B = cJSON_GetObjectItem(body, "Body");
  const cJSON *eq = cJSON_GetObjectItem(B, "Earthquake");
  const cJSON *hypo = cJSON_GetObjectItem(cJSON_GetObjectItem(eq, "Hypocenter"), "Area");
  const cJSON *obs = cJSON_GetObjectItem(cJSON_GetObjectItem(B, "Intensity"), "Observation");
  const char *cod = cJSON_GetStringValue(cJSON_GetObjectItem(hypo, "Coordinate"));
  if (!cod) cod = cJSON_GetStringValue(cJSON_GetObjectItem(ent, "cod"));
  double la, lo, dp = 0; int hd = 0;
  int hc = jma_coord(cod, &la, &lo, &dp, &hd);
  cJSON *ev = cJSON_AddObjectToObject(o, "event");
  const char *x = cJSON_GetStringValue(cJSON_GetObjectItem(ent, "eid"));
  if (!x) x = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(body, "Head"), "EventID"));
  add_str_or_null(ev, "eid", x);
  x = cJSON_GetStringValue(cJSON_GetObjectItem(eq, "OriginTime"));
  add_str_or_null(ev, "origin_time", x ? x : cJSON_GetStringValue(cJSON_GetObjectItem(ent, "at")));
  x = cJSON_GetStringValue(cJSON_GetObjectItem(hypo, "Name"));
  add_str_or_null(ev, "place", x ? x : cJSON_GetStringValue(cJSON_GetObjectItem(ent, "anm")));
  x = cJSON_GetStringValue(cJSON_GetObjectItem(hypo, "enName"));
  add_str_or_null(ev, "place_en", x ? x : cJSON_GetStringValue(cJSON_GetObjectItem(ent, "en_anm")));
  const char *mg = cJSON_GetStringValue(cJSON_GetObjectItem(eq, "Magnitude"));
  if (!mg) mg = cJSON_GetStringValue(cJSON_GetObjectItem(ent, "mag"));
  double mv; char *me = NULL;
  if (mg && (mv = strtod(mg, &me), me != mg) && isfinite(mv)) cJSON_AddNumberToObject(ev, "magnitude", mv);
  else cJSON_AddNullToObject(ev, "magnitude");
  x = cJSON_GetStringValue(cJSON_GetObjectItem(obs, "MaxInt"));
  add_str_or_null(ev, "max_intensity", x ? x : cJSON_GetStringValue(cJSON_GetObjectItem(ent, "maxi")));
  if (hc) { cJSON_AddNumberToObject(ev, "lat", la); cJSON_AddNumberToObject(ev, "lon", lo); }
  else { cJSON_AddNullToObject(ev, "lat"); cJSON_AddNullToObject(ev, "lon"); }
  if (hc && hd) cJSON_AddNumberToObject(ev, "depth_km", dp); else cJSON_AddNullToObject(ev, "depth_km");
  add_str_or_null(ev, "headline", cJSON_GetStringValue(cJSON_GetObjectItem(
    cJSON_GetObjectItem(cJSON_GetObjectItem(body, "Head"), "Headline"), "Text")));
  add_str_or_null(ev, "file", file);
  char url[256]; snprintf(url, sizeof url, "%s%s", JMA_BASE, file ? file : "");
  add_str_or_null(ev, "url", file ? url : NULL);
  cJSON *sts = cJSON_AddArrayToObject(o, "stations");
  JMA_EACH(pref, cJSON_GetObjectItem(obs, "Pref"))
    JMA_EACH(area, cJSON_GetObjectItem(pref, "Area"))
      JMA_EACH(city, cJSON_GetObjectItem(area, "City"))
        JMA_EACH(stn, cJSON_GetObjectItem(city, "IntensityStation")) {
          const cJSON *ll = cJSON_GetObjectItem(stn, "latlon");
          const cJSON *jl = cJSON_GetObjectItem(ll, "lat"), *jo = cJSON_GetObjectItem(ll, "lon");
          double sla = cJSON_IsNumber(jl) ? jl->valuedouble : (cJSON_IsString(jl) ? atof(jl->valuestring) : NAN);
          double slo = cJSON_IsNumber(jo) ? jo->valuedouble : (cJSON_IsString(jo) ? atof(jo->valuestring) : NAN);
          if (!isfinite(sla) || !isfinite(slo)) continue;
          cJSON *s = cJSON_CreateObject();
          add_str_or_null(s, "name", cJSON_GetStringValue(cJSON_GetObjectItem(stn, "Name")));
          add_str_or_null(s, "name_en", cJSON_GetStringValue(cJSON_GetObjectItem(stn, "enName")));
          add_str_or_null(s, "code", cJSON_GetStringValue(cJSON_GetObjectItem(stn, "Code")));
          add_str_or_null(s, "int", cJSON_GetStringValue(cJSON_GetObjectItem(stn, "Int")));
          add_str_or_null(s, "city", cJSON_GetStringValue(cJSON_GetObjectItem(city, "Name")));
          add_str_or_null(s, "pref", cJSON_GetStringValue(cJSON_GetObjectItem(pref, "Name")));
          cJSON_AddNumberToObject(s, "lat", sla);
          cJSON_AddNumberToObject(s, "lon", slo);
          cJSON_AddItemToArray(sts, s);
        }
  cJSON_AddStringToObject(o, "source", "jma_bosai");
  cJSON_Delete(body);
  cJSON_Delete(list);
  return done(o, st, 200);
}

char *worldapi_route(db_handle *db, const char *tenant, const char *id,
                     const char *qs, int is_operator, int *status) {
  (void)is_operator;
  if (!id) id = "";
  if (!strcmp(id, "/dossier/jma-quake")) return dossier_jma_quake(qs, status);
  if (!strcmp(id, "/places/nearest")) return places_nearest(db, qs, status);
  if (!strcmp(id, "/places/search")) return places_search(db, qs, status);
  if (!strcmp(id, "/places/country")) return places_country(db, qs, status);
  if (!strcmp(id, "/places/directions")) return places_directions(qs, status);
  if (!strcmp(id, "/sanctions") || !strcmp(id, "/sanctions/")) return sanctions_q(qs, status);
  if (!strcmp(id, "/sanctions/crosscheck")) return sanctions_xc(db, qs, status);
  if (!strcmp(id, "/dossier") || !strcmp(id, "/dossier/")) return dossier(db, tenant, qs, status);
  if (!strcmp(id, "/digest") || !strcmp(id, "/digest/")) return world_digest(db, tenant, qs, 0, status);
  return errj(status, 404, "not_found");
}
