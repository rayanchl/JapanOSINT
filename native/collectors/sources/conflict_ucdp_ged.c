/* collectors/sources/conflict_ucdp_ged.c
 * UCDP GED Candidate — the Uppsala Conflict Data Program's monthly release of
 * georeferenced organised-violence events (state-based, non-state, one-sided),
 * each with its own coordinates, dates, actors and fatality estimates.
 *
 * API (measured 2026-12-09): https://ucdpapi.pcr.uu.se/api/gedevents/<version>
 *   - every request needs the header `x-ucdp-access-token`; without it the
 *     API answers 401 "API token required" (tokens are issued by the API
 *     maintainer on request — ucdp.uu.se/apidocs). Unset → gated, nothing sent.
 *   - limit 5,000 requests a day, errors included.
 *   - paging: ?pagesize=&page= ; the envelope carries TotalCount, TotalPages,
 *     NextPageUrl and Result[]. The docs say a page past the end may 500
 *     rather than answer empty, so the walk follows NextPageUrl and stops
 *     when the server gives none.
 *   - Candidate monthly versions are "YY.0.M" (26.0.10 was the latest listed
 *     on 2026-12-09). UCDP_GED_VERSION pins one; unset, the run asks the
 *     current year's months newest first (then last year's) with pagesize=1
 *     and takes the first version the API answers with a Result array.
 *
 * Every event is stored whole (every field UCDP sends), as a Point at UCDP's
 * own latitude/longitude, keyed by UCDP's event `id`. `where_prec` (1 exact
 * location … 7 country) is kept so a reader can tell a town from a country
 * centroid — nothing is moved or dropped on that basis here.
 *
 * Licence: UCDP data, CC BY 4.0 — cite Sundberg & Melander (2013) and the
 * Candidate dataset paper (Hegre et al. 2020). */
#include "lib/jocore.h"
#include "source.h"
#include "lib/geojson.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "_credential_notice.inc"

#define UCDP_ID   "ucdp-ged-candidate"
#define UCDP_BASE "https://ucdpapi.pcr.uu.se/api/gedevents/"
#define UCDP_PAGESIZE 1000
#define UCDP_PAGE_CEILING 400          /* 400,000 events: a year of GED is ~25k */

static const char *const UCDP_ENV[] = { "UCDP_ACCESS_TOKEN", NULL };

static cJSON *ucdp_get(const source_ctx *ctx, const char *url, const char *token) {
  char hdr[512];
  snprintf(hdr, sizeof hdr, "x-ucdp-access-token: %s", token);
  const char *hdrs[] = { hdr, "Accept: application/json", NULL };
  char *body = jo_get_t(ctx, url, hdrs, UCDP_ID, 60000);
  if (!body) return NULL;
  cJSON *doc = cJSON_Parse(body);
  free(body);
  if (!doc || !cJSON_IsArray(cJSON_GetObjectItem(doc, "Result"))) {
    cJSON_Delete(doc);
    return NULL;                     /* a 200 that is not the envelope is a failure */
  }
  return doc;
}

static const char *violence_label(int t) {
  switch (t) {
    case 1: return "State-based conflict";
    case 2: return "Non-state conflict";
    case 3: return "One-sided violence";
    default: return "Organised violence";
  }
}

/* Result[] → Point features carrying every field. */
static int ucdp_emit(intel_sink *sink, const char *version, cJSON *res) {
  cJSON *feats = cJSON_CreateArray();
  cJSON *e;
  cJSON_ArrayForEach(e, res) {
    cJSON *lat = cJSON_GetObjectItem(e, "latitude");
    cJSON *lon = cJSON_GetObjectItem(e, "longitude");
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "type", "Feature");
    if (cJSON_IsNumber(lat) && cJSON_IsNumber(lon)) {
      cJSON *g = cJSON_AddObjectToObject(f, "geometry");
      cJSON_AddStringToObject(g, "type", "Point");
      cJSON *c = cJSON_AddArrayToObject(g, "coordinates");
      cJSON_AddItemToArray(c, cJSON_CreateNumber(lon->valuedouble));
      cJSON_AddItemToArray(c, cJSON_CreateNumber(lat->valuedouble));
    } else {
      cJSON_AddNullToObject(f, "geometry");
    }
    cJSON *p = cJSON_Duplicate(e, 1);
    cJSON *id = cJSON_GetObjectItem(e, "id");
    char uid[96] = {0};
    if (cJSON_IsNumber(id)) snprintf(uid, sizeof uid, "ucdp-ged|%.0f", id->valuedouble);
    else if (cJSON_IsString(id)) snprintf(uid, sizeof uid, "ucdp-ged|%s", id->valuestring);
    if (uid[0]) cJSON_AddStringToObject(p, "uid", uid);
    cJSON *tv = cJSON_GetObjectItem(e, "type_of_violence");
    int t = cJSON_IsNumber(tv) ? tv->valueint : 0;
    const char *dyad = jo_sv(e, "dyad_name");
    const char *where = jo_sv(e, "where_coordinates");
    char title[512];
    snprintf(title, sizeof title, "%s: %s%s%s%s", violence_label(t),
             dyad ? dyad : "(dyad not named)", where ? " (" : "", where ? where : "",
             where ? ")" : "");
    cJSON_AddStringToObject(p, "title", title);
    cJSON_AddStringToObject(p, "violence_type_label", violence_label(t));
    const char *ds = jo_sv(e, "date_start");
    if (ds && strlen(ds) >= 10) {
      char pub[32];
      snprintf(pub, sizeof pub, "%.10sT00:00:00Z", ds);
      cJSON_AddStringToObject(p, "published_at", pub);
    }
    cJSON_AddStringToObject(p, "record_type", "conflict-event");
    cJSON_AddStringToObject(p, "ucdp_version", version);
    cJSON_AddStringToObject(p, "dataset", "UCDP GED Candidate");
    cJSON_AddStringToObject(p, "link", "https://ucdp.uu.se/");
    cJSON_AddStringToObject(p, "geo_precision", "ucdp-where_prec");
    cJSON_AddStringToObject(p, "attribution", "UCDP Georeferenced Event Dataset (CC BY 4.0)");
    cJSON_AddItemToObject(f, "properties", p);
    cJSON_AddItemToArray(feats, f);
  }
  int n = geojson_emit_features(sink, UCDP_ID, feats);
  cJSON_Delete(feats);
  return n;
}

/* Newest Candidate monthly version the API answers, into out. 0 on success. */
static int ucdp_find_version(const source_ctx *ctx, const char *token,
                             char *out, size_t cap) {
  time_t now = time(NULL);
  struct tm tm;
  if (!gmtime_r(&now, &tm)) return -1;
  int yy = (tm.tm_year + 1900) % 100;
  for (int y = yy; y >= yy - 1; y--) {
    int top = (y == yy) ? tm.tm_mon + 1 : 12;
    for (int m = top; m >= 1; m--) {
      char v[32], url[160];
      snprintf(v, sizeof v, "%02d.0.%d", y, m);
      snprintf(url, sizeof url, UCDP_BASE "%s?pagesize=1", v); /* exhaustive-ok: a one-row probe that only asks whether this version exists */
      cJSON *doc = ucdp_get(ctx, url, token);
      if (doc) {
        cJSON_Delete(doc);
        snprintf(out, cap, "%s", v);
        return 0;
      }
      long st = jo_last_status();
      if (st == 401 || st == 403 || st == 429 || st == 0) return -1;  /* refused, not missing */
    }
  }
  return -1;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *token = jo_env("UCDP_ACCESS_TOKEN");
  if (!token)
    return jo_needs_credential(sink, UCDP_ID, "UCDP GED API", UCDP_ENV, UCDP_BASE,
                               "an access token from the UCDP API maintainer (ucdp.uu.se/apidocs)");
  char version[32];
  const char *pin = jo_env("UCDP_GED_VERSION");
  if (pin) snprintf(version, sizeof version, "%s", pin);
  else if (ucdp_find_version(ctx, token, version, sizeof version) != 0) {
    fprintf(stderr, "[" UCDP_ID "] no Candidate version answered (status %ld)\n", jo_last_status());
    return -1;
  }
  /* The walk follows the envelope's own NextPageUrl (the server hands us the
   * exact URL; nothing about its page base is assumed) until it is empty. */
  int emitted = 0, pages = 0, complete = 0;
  long total = -1;
  char url[1024];
  snprintf(url, sizeof url, UCDP_BASE "%s?pagesize=%d", version, UCDP_PAGESIZE);
  while (pages < UCDP_PAGE_CEILING) {
    cJSON *doc = ucdp_get(ctx, url, token);
    if (!doc) {
      fprintf(stderr, "[" UCDP_ID "] page %d failed (status %ld)\n", pages, jo_last_status());
      if (pages == 0) return -1;
      jo_trunc_notice(sink, UCDP_ID, url, emitted, total,
                      "a later page of the UCDP GED Candidate walk failed",
                      "the next run walks the release again from its first page");
      break;
    }
    pages++;
    cJSON *tc = cJSON_GetObjectItem(doc, "TotalCount");
    if (cJSON_IsNumber(tc)) total = (long)tc->valuedouble;
    int n = ucdp_emit(sink, version, cJSON_GetObjectItem(doc, "Result"));
    if (n > 0) emitted += n;
    const char *next = jo_sv(doc, "NextPageUrl");
    if (!next || !next[0] || strlen(next) >= sizeof url || n <= 0) {
      complete = 1;
      cJSON_Delete(doc);
      break;
    }
    snprintf(url, sizeof url, "%s", next);
    cJSON_Delete(doc);
  }
  if (!complete && pages >= UCDP_PAGE_CEILING)
    jo_trunc_notice(sink, UCDP_ID, url, emitted, total,
                    "the release has more pages than one run walks",
                    "raise UCDP_PAGE_CEILING in conflict_ucdp_ged.c");
  fprintf(stderr, "[" UCDP_ID "] version %s: emitted %d of %ld\n", version, emitted, total);
  return 0;
}

static const source_def conflict_ucdp_ged_def = {
  .id = UCDP_ID, .collector = "intelligence",
  .name = "UCDP GED Candidate — georeferenced organised-violence events",
  .name_ja = "UCDP GED 候補版 紛争イベント",
  .update_interval_sec = 86400, .run = run,
  .category = "defense", .type = "api", .url = UCDP_BASE,
  .description = "Uppsala Conflict Data Program's monthly Candidate release of the Georeferenced "
                 "Event Dataset: every state-based, non-state and one-sided violence event with "
                 "its coordinates, location precision, dates, actors and best/low/high fatality "
                 "estimates. Needs UCDP_ACCESS_TOKEN.",
  .license = "UCDP data, CC BY 4.0.",
  .free_tier = 1,
};
REGISTER_SOURCE(conflict_ucdp_ged_def)
