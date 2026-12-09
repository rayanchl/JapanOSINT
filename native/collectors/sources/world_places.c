/* collectors/sources/world_places.c — GeoNames place list (OSIRIS "places").
 *
 * Ported from OSIRIS tools/build-places.mjs (MIT, see the stale clone's
 * server/src/world/OSIRIS-LICENSE.txt) — but as a scheduled FEED instead of a
 * JSON file shipped in the tree: the engine fetches GeoNames itself, stores
 * every row, and core/worldplaces.c builds its in-memory index from what was
 * stored. Nothing about a place is ever known here that GeoNames did not say.
 *
 *   https://download.geonames.org/export/dump/cities5000.zip     (one TSV:
 *        every town of 5,000+ people, 19 columns, no header)
 *   https://download.geonames.org/export/dump/countryInfo.txt    (# comments,
 *        19 columns per country)
 *   https://download.geonames.org/export/dump/admin1CodesASCII.txt
 *        (CC.A1 \t name \t asciiname \t geonameid)
 *
 * Emits (rule 2, everything fetched):
 *   geonames-place    one per cities5000 row, geocoded, all 19 columns named,
 *                     plus the country / region NAMES joined in
 *   geonames-country  one per countryInfo row, every column named (no point:
 *                     GeoNames gives a country no coordinate in this file)
 *   geonames-admin1   one per first-level region, every column named
 *
 * Licence: GeoNames, CC BY 4.0 — attribution carried on every row. */
#include "source.h"
#include "third_party/cJSON.h"
#include "lib/zipread.h"
#include "core/worldplaces.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "_jp_osint.inc"

#define GN_BASE   "https://download.geonames.org/export/dump/"
#define GN_ATTR   "Places © GeoNames (https://www.geonames.org), CC BY 4.0"

static const char *CITY_COLS[19] = {
  "geonameid", "name", "asciiname", "alternatenames", "latitude", "longitude",
  "feature_class", "feature_code", "country_code", "cc2", "admin1_code",
  "admin2_code", "admin3_code", "admin4_code", "population", "elevation",
  "dem", "timezone", "modification_date" };
static const char *COUNTRY_COLS[19] = {
  "iso", "iso3", "iso_numeric", "fips", "country", "capital", "area_sq_km",
  "population", "continent", "tld", "currency_code", "currency_name", "phone",
  "postal_code_format", "postal_code_regex", "languages", "geonameid",
  "neighbours", "equivalent_fips_code" };
static const char *ADMIN1_COLS[4] = { "code", "name", "asciiname", "geonameid" };

/* Split one TSV line in place: GeoNames dumps are unquoted, so a tab is always
 * a separator (a quote-aware CSV reader would misread the `"` that occur in
 * alternatenames). Returns the number of fields. */
static int tsv_split(char *line, char **f, int cap) {
  int n = 0;
  char *p = line;
  while (n < cap) {
    f[n++] = p;
    char *t = strchr(p, '\t');
    if (!t) break;
    *t = 0; p = t + 1;
  }
  size_t L = strlen(f[n - 1]);
  while (L && (f[n - 1][L - 1] == '\r' || f[n - 1][L - 1] == '\n')) f[n - 1][--L] = 0;
  return n;
}

/* A tiny map code -> name, for the joins. Linear but built once per run over
 * ~250 countries / ~3,900 regions, and looked up through a sorted array. */
typedef struct { char *code; char *name; } kv;
static int kv_cmp(const void *a, const void *b) {
  return strcmp(((const kv *)a)->code, ((const kv *)b)->code);
}
static const char *kv_get(const kv *v, int n, const char *code) {
  kv k = { (char *)code, NULL };
  const kv *r = n ? bsearch(&k, v, (size_t)n, sizeof *v, kv_cmp) : NULL;
  return r ? r->name : NULL;
}

static cJSON *row_props(char **f, int nf, const char **cols, int ncols) {
  cJSON *p = cJSON_CreateObject();
  for (int i = 0; i < ncols; i++)
    cJSON_AddStringToObject(p, cols[i], i < nf ? f[i] : "");
  cJSON_AddStringToObject(p, "attribution", GN_ATTR);
  cJSON_AddStringToObject(p, "license", "CC BY 4.0");
  return p;
}

static int emit_row(intel_sink *sink, const char *rtype, const char *key,
                    const char *title, cJSON *props, int has_geo, double lat,
                    double lon, const char *published, const char *link) {
  char *pj = cJSON_PrintUnformatted(props);
  intel_item it = {0};
  it.remote_key = key;
  it.title = title;
  it.link = link;
  it.lang = "en";
  it.published_at = (published && *published) ? published : NULL;
  it.record_type = rtype;
  it.has_geo = has_geo; it.lat = lat; it.lon = lon;
  it.properties_json = pj;
  it.tags_json = "[\"geonames\",\"places\",\"gazetteer\"]";
  int rc = sink->emit(sink, &it);
  free(pj);
  return rc >= 0 ? 1 : 0;
}

static char *get_bytes(const source_ctx *ctx, const char *url, size_t *len) {
  http_response r = {0};
  int rc = http_request(ctx->http, "GET", url, NULL, NULL, 0, 180000, 1, &r);
  *jo__last_status_slot() = rc ? 0 : r.status;
  if (rc || r.status != 200 || !r.body) {
    fprintf(stderr, "[world-geonames-places] %s http status=%ld\n", url, r.status);
    http_response_free(&r);
    return NULL;
  }
  char *b = r.body; *len = r.body_len; r.body = NULL;
  http_response_free(&r);
  return b;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  char *cinfo = jo_get_t(ctx, GN_BASE "countryInfo.txt", NULL,
                         "world-geonames-places", 60000);
  if (!cinfo) return jo_fail_rc(jo_last_status(), 0);
  char *a1 = jo_get_t(ctx, GN_BASE "admin1CodesASCII.txt", NULL,
                      "world-geonames-places", 60000);
  if (!a1) { free(cinfo); return jo_fail_rc(jo_last_status(), 0); }
  size_t zl = 0;
  char *zip = get_bytes(ctx, GN_BASE "cities5000.zip", &zl);
  if (!zip) { free(cinfo); free(a1); return jo_fail_rc(jo_last_status(), 0); }
  size_t tl = 0;
  char *tsv = zip_find_entry(zip, zl, "cities5000.txt", &tl);
  free(zip);
  if (!tsv) {
    fprintf(stderr, "[world-geonames-places] cities5000.zip: no readable "
                    "cities5000.txt entry\n");
    free(cinfo); free(a1);
    return -1;                       /* a 200 that is not the archive: failed */
  }

  int emitted = 0;
  /* countries */
  kv *cn = NULL; int ncn = 0, ccap = 0;
  char *save = NULL;
  for (char *ln = strtok_r(cinfo, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) {
    if (ln[0] == '#' || !ln[0] || ln[0] == '\r') continue;
    char *f[19]; int nf = tsv_split(ln, f, 19);
    if (nf < 5 || !f[0][0]) continue;
    cJSON *p = row_props(f, nf, COUNTRY_COLS, 19);
    char key[32]; snprintf(key, sizeof key, "country|%s", f[0]);
    char link[96]; snprintf(link, sizeof link, "https://www.geonames.org/countries/%s/", f[0]);
    emitted += emit_row(sink, "geonames-country", key, f[4], p, 0, 0, 0, NULL, link);
    cJSON_Delete(p);
    if (ncn == ccap) { ccap = ccap ? ccap * 2 : 256; cn = realloc(cn, sizeof *cn * (size_t)ccap); }
    cn[ncn].code = strdup(f[0]); cn[ncn].name = strdup(f[4]); ncn++;
  }
  qsort(cn, (size_t)ncn, sizeof *cn, kv_cmp);

  /* first-level regions */
  kv *rg = NULL; int nrg = 0, rcap = 0;
  save = NULL;
  for (char *ln = strtok_r(a1, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) {
    if (!ln[0] || ln[0] == '#' || ln[0] == '\r') continue;
    char *f[4]; int nf = tsv_split(ln, f, 4);
    if (nf < 2 || !f[0][0]) continue;
    cJSON *p = row_props(f, nf, ADMIN1_COLS, 4);
    char key[64]; snprintf(key, sizeof key, "admin1|%s", f[0]);
    char link[96] = "";
    if (nf >= 4 && f[3][0]) snprintf(link, sizeof link, "https://www.geonames.org/%s", f[3]);
    emitted += emit_row(sink, "geonames-admin1", key, f[1], p, 0, 0, 0, NULL,
                        link[0] ? link : NULL);
    cJSON_Delete(p);
    if (nrg == rcap) { rcap = rcap ? rcap * 2 : 1024; rg = realloc(rg, sizeof *rg * (size_t)rcap); }
    rg[nrg].code = strdup(f[0]); rg[nrg].name = strdup(f[1]); nrg++;
  }
  qsort(rg, (size_t)nrg, sizeof *rg, kv_cmp);

  /* towns */
  int towns = 0, bad = 0;
  char *p = tsv;
  while (p && *p) {
    char *nl = strchr(p, '\n');
    if (nl) *nl = 0;
    if (*p) {
      char *f[19]; int nf = tsv_split(p, f, 19);
      char *e1 = NULL, *e2 = NULL;
      double lat = nf > 5 ? strtod(f[4], &e1) : 0, lon = nf > 5 ? strtod(f[5], &e2) : 0;
      if (nf < 19 || !f[0][0] || !f[1][0] || e1 == f[4] || e2 == f[5]) { bad++; }
      else {
        cJSON *pr = row_props(f, nf, CITY_COLS, 19);
        const char *country = kv_get(cn, ncn, f[8]);
        char a1k[64]; snprintf(a1k, sizeof a1k, "%s.%s", f[8], f[10]);
        const char *region = f[10][0] ? kv_get(rg, nrg, a1k) : NULL;
        cJSON_AddStringToObject(pr, "country_name", country ? country : "");
        cJSON_AddStringToObject(pr, "admin1_name", region ? region : "");
        char title[512];
        if (region && country && strcmp(region, f[1]))
          snprintf(title, sizeof title, "%s, %s, %s", f[1], region, country);
        else if (country)
          snprintf(title, sizeof title, "%s, %s", f[1], country);
        else snprintf(title, sizeof title, "%s", f[1]);
        char link[64]; snprintf(link, sizeof link, "https://www.geonames.org/%s", f[0]);
        emitted += emit_row(sink, "geonames-place", f[0], title, pr, 1, lat, lon,
                            f[18], link);
        cJSON_Delete(pr);
        towns++;
      }
    }
    p = nl ? nl + 1 : NULL;
  }
  for (int i = 0; i < ncn; i++) { free(cn[i].code); free(cn[i].name); }
  for (int i = 0; i < nrg; i++) { free(rg[i].code); free(rg[i].name); }
  free(cn); free(rg); free(tsv); free(cinfo); free(a1);
  if (bad) {
    /* Rows that are not 19 tab-separated columns with a point: said in-band. */
    cJSON *n = cJSON_CreateObject();
    cJSON_AddNumberToObject(n, "rows_unparsed", bad);
    cJSON_AddNumberToObject(n, "rows_emitted", towns);
    cJSON_AddStringToObject(n, "file", "cities5000.txt");
    emit_row(sink, "collector-shape-notice", "geonames|unparsed-rows",
             "GeoNames cities5000: rows that were not 19 columns with a point",
             n, 0, 0, 0, NULL, GN_BASE);
    cJSON_Delete(n);
  }
  fprintf(stderr, "[world-geonames-places] countries=%d regions=%d towns=%d "
                  "unparsed=%d emitted=%d\n", ncn, nrg, towns, bad, emitted);
  worldplaces_invalidate();
  return 0;
}

static const source_def world_geonames_places_def = {
  .id = "world-geonames-places", .collector = "geospatial",
  .name = "GeoNames cities5000 + countries + regions",
  .name_ja = "GeoNames 地名リスト (人口5千以上の都市・国・地域)",
  .update_interval_sec = 7 * 86400, .run = run,
  .category = "geospatial", .type = "dataset",
  .url = "https://download.geonames.org/export/dump/",
  .description = "Every town of 5,000+ people (cities5000), every country "
    "(countryInfo) and first-level region (admin1) from the GeoNames dumps, all "
    "columns. Feeds the engine's place index: nearest town, place search, "
    "country facts and the geotagging of news by place name (OSIRIS places, MIT).",
  .license = "CC BY 4.0 — GeoNames (https://www.geonames.org)",
  .free_tier = 1,
};
REGISTER_SOURCE(world_geonames_places_def)
