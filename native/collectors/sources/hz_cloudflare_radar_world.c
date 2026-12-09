/* collectors/sources/hz_cloudflare_radar_world.c
 * Cloudflare Radar, worldwide internet-health products (the JP-scoped summary
 * is cloudflare-radar-jp; this is the rest of the world, not a duplicate:
 * different endpoints, every country).
 *
 *   cloudflare-radar-outages     GET /radar/annotations/outages?dateRange=7d
 *                                — every outage annotation of the last 7 days:
 *                                scope, cause/type, start/end, the affected
 *                                locations and ASNs with their details.
 *   cloudflare-radar-l3-origins  GET /radar/attacks/layer3/top/locations/origin
 *                                ?dateRange=1d — the ranking of source
 *                                countries of layer-3 DDoS traffic Cloudflare
 *                                mitigated, with each country's share.
 *
 * CREDENTIAL: CLOUDFLARE_API_TOKEN (a free token with the "Radar: Read"
 * permission). Unset → jo_needs_credential (gated, not an empty source).
 *
 * GEOMETRY (R2): NONE. Both products name COUNTRIES (ISO alpha-2), never a
 * position. Placing a country-level outage on an "eyeballed" centroid — what
 * the OSIRIS reference did, with random jitter — is the invented geometry
 * the source contract forbids. Rows are searchable, filterable by
 * `country_iso2`, and appear in the feed; they are not map points.
 *
 * PAGING (rule 2): annotations take limit/offset; pages are read until a short
 * page, the ceiling (jo_page_max) being disclosed if hit. The attack ranking
 * is a top-N with no offset: it asks for limit=250, above the ~250 ISO
 * countries that exist, so the whole ranking comes back.
 * A Radar answer with "success": false is a failed fetch, never an empty one.
 */
#include "lib/jocore.h"
#include "source.h"
#include "lib/pagewalk.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "_credential_notice.inc"

#define CF_HOST  "https://api.cloudflare.com"
#define CF_RADAR CF_HOST "/client/v4/radar"

static const char *const CF_ENV[] = { "CLOUDFLARE_API_TOKEN", NULL };

/* GET → parsed Radar envelope's `result`, or NULL (failure). *doc_out owns it. */
static cJSON *cf_get(const source_ctx *ctx, const char *url, const char *svc,
                     const char *token, cJSON **doc_out) {
  char auth[512];
  snprintf(auth, sizeof auth, "Authorization: Bearer %s", token);
  const char *hdrs[] = { auth, "Accept: application/json", NULL };
  char *body = jo_get(ctx, url, hdrs, svc);
  *doc_out = NULL;
  if (!body) return NULL;
  cJSON *doc = cJSON_Parse(body);
  free(body);
  if (!doc) { fprintf(stderr, "[%s] parse fail\n", svc); return NULL; }
  cJSON *ok = cJSON_GetObjectItem(doc, "success");
  if (cJSON_IsFalse(ok)) {
    cJSON *errs = cJSON_GetObjectItem(doc, "errors");
    cJSON *e0 = cJSON_IsArray(errs) ? cJSON_GetArrayItem(errs, 0) : NULL; /* exhaustive-ok: the first error message is logged; the refusal itself fails the run */
    const char *msg = e0 ? jo_sv(e0, "message") : NULL;
    fprintf(stderr, "[%s] Radar refused: %s\n", svc, msg ? msg : "(no message)");
    cJSON_Delete(doc);
    return NULL;
  }
  cJSON *res = cJSON_GetObjectItem(doc, "result");
  if (!cJSON_IsObject(res)) { cJSON_Delete(doc); return NULL; }
  *doc_out = doc;
  return res;
}

/* pw_walk fetcher: the Radar envelope with the bearer token; a refused or
 * unreadable answer is NULL (a failed page), never an empty one. */
static cJSON *cf_fetch(const source_ctx *ctx, const char *url, void *ud) {
  cJSON *doc = NULL;
  cf_get(ctx, url, "cloudflare-radar-outages", (const char *)ud, &doc);
  return doc;
}

static int cf_outage_page(const source_ctx *ctx, intel_sink *sink, const char *svc,
                          cJSON *doc, void *ud, int *seen) {
  (void)ctx; (void)ud;
  cJSON *res = cJSON_GetObjectItem(doc, "result");
  cJSON *anns = res ? cJSON_GetObjectItem(res, "annotations") : NULL;
  *seen = cJSON_IsArray(anns) ? cJSON_GetArraySize(anns) : 0;
  int emitted = 0;
  cJSON *a;
  cJSON_ArrayForEach(a, anns) {
    const char *id = jo_sv(a, "id");
    cJSON *props = cJSON_Duplicate(a, 1);          /* everything Radar sent */
    cJSON *locs = cJSON_GetObjectItem(a, "locations");
    char cc[512] = {0};
    if (cJSON_IsArray(locs)) {
      cJSON *l; size_t off = 0;
      cJSON_ArrayForEach(l, locs) if (cJSON_IsString(l) && off + 4 < sizeof cc)
        off += (size_t)snprintf(cc + off, sizeof cc - off, "%s%s", off ? "," : "", l->valuestring);
      cJSON *first = cJSON_GetArrayItem(locs, 0); /* exhaustive-ok: country_iso2 is a filter convenience; every location stays in props.locations */
      if (cJSON_IsString(first))
        cJSON_AddStringToObject(props, "country_iso2", first->valuestring);
    }
    cJSON *out = cJSON_GetObjectItem(a, "outage");
    const char *cause = out ? jo_sv(out, "outageCause") : NULL;
    const char *otype = out ? jo_sv(out, "outageType") : NULL;
    cJSON_AddStringToObject(props, "service", svc);
    char *pj = cJSON_PrintUnformatted(props);
    cJSON_Delete(props);

    const char *desc = jo_sv(a, "description");
    char title[400];
    snprintf(title, sizeof title, "Internet outage%s%s%s%s",
             cc[0] ? " - " : "", cc, (cause || otype) ? " · " : "",
             cause ? cause : (otype ? otype : ""));
    char key[440];
    snprintf(key, sizeof key, "cf-outage|%s", id ? id : title);

    intel_item it = {0};
    it.remote_key      = key;
    it.title           = title;
    it.summary         = desc;
    it.body            = desc;
    it.link            = jo_sv(a, "linkedUrl");
    it.lang            = "en";
    it.published_at    = jo_sv(a, "startDate");
    it.record_type     = "internet-outage";
    it.properties_json = pj;
    it.tags_json       = "[\"internet\",\"outage\",\"cloudflare-radar\"]";
    if (sink->emit(sink, &it) >= 0) emitted++;
    free(pj);
  }
  return emitted;
}

static int cf_outages(const source_ctx *ctx, intel_sink *sink, const char *token) {
  /* limit/offset is a pair lib/pagewalk advances; it discloses a ceiling or
   * a failed later page as a collector-truncation-notice. */
  int n = pw_walk(ctx, sink, "cloudflare-radar-outages",
                  CF_RADAR "/annotations/outages?dateRange=7d&format=json&limit=100&offset=0", /* exhaustive-ok: pw_walk advances limit/offset to the end and discloses a ceiling */
                  cf_fetch, cf_outage_page, (void *)token);
  if (n < 0) return -1;
  fprintf(stderr, "[cloudflare-radar-outages] emitted %d\n", n);
  return 0;
}

static int cf_origins(const source_ctx *ctx, intel_sink *sink, const char *token) {
  const char *svc = "cloudflare-radar-l3-origins";
  cJSON *doc = NULL;
  cJSON *res = cf_get(ctx, /* exhaustive-ok: a top-N ranking with no offset or next link; limit=250 covers every country */
    CF_RADAR "/attacks/layer3/top/locations/origin?dateRange=1d&format=json&limit=250", /* exhaustive-ok: a top-N ranking with no offset; 250 exceeds the number of ISO countries */
    svc, token, &doc);
  if (!res) return -1;
  cJSON *rows = cJSON_GetObjectItem(res, "top_0");
  cJSON *meta = cJSON_GetObjectItem(res, "meta");
  cJSON *dr = meta ? cJSON_GetObjectItem(meta, "dateRange") : NULL;
  cJSON *dr0 = cJSON_IsArray(dr) ? cJSON_GetArrayItem(dr, 0) : NULL; /* exhaustive-ok: a top-N answer carries one dateRange (its window) */
  const char *end = dr0 ? jo_sv(dr0, "endTime") : NULL;
  int emitted = 0;
  cJSON *r;
  cJSON_ArrayForEach(r, rows) {
    const char *cc = jo_sv(r, "originCountryAlpha2");
    const char *nm = jo_sv(r, "originCountryName");
    if (!cc && !nm) continue;
    cJSON *props = cJSON_Duplicate(r, 1);
    if (cc) cJSON_AddStringToObject(props, "country_iso2", cc);
    if (dr0) cJSON_AddItemToObject(props, "date_range", cJSON_Duplicate(dr0, 1));
    cJSON_AddStringToObject(props, "service", svc);
    char *pj = cJSON_PrintUnformatted(props);
    cJSON_Delete(props);
    const char *val = jo_sv(r, "value");
    char title[256];
    snprintf(title, sizeof title, "L3 DDoS origin: %s%s%s%%", nm ? nm : cc,
             val ? " — " : "", val ? val : "");
    if (!val) title[strlen(title) - 1] = 0;
    /* One row per country per ranking window: the window's end is part of
     * the identity, so yesterday's share is not overwritten by today's. */
    char key[440];
    snprintf(key, sizeof key, "cf-l3-origin|%s|%s", cc ? cc : nm, end ? end : "");
    intel_item it = {0};
    it.remote_key      = key;
    it.title           = title;
    it.link            = "https://radar.cloudflare.com/security/network-layer";
    it.lang            = "en";
    it.published_at    = end;
    it.record_type     = "ddos-origin-share";
    it.properties_json = pj;
    it.tags_json       = "[\"internet\",\"ddos\",\"cloudflare-radar\"]";
    if (sink->emit(sink, &it) >= 0) emitted++;
    free(pj);
  }
  cJSON_Delete(doc);
  fprintf(stderr, "[%s] emitted %d\n", svc, emitted);
  return 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *id = ctx->source_id;
  if (!id) return -1;
  const char *token = jo_env("CLOUDFLARE_API_TOKEN");
  if (!token)
    return jo_needs_credential(sink, id, "Cloudflare Radar", CF_ENV, CF_RADAR,
                               "free Cloudflare API token with Radar:Read");
  if (strcmp(id, "cloudflare-radar-outages") == 0)    return cf_outages(ctx, sink, token);
  if (strcmp(id, "cloudflare-radar-l3-origins") == 0) return cf_origins(ctx, sink, token);
  return -1;
}

static const source_def hz_cf_outages_def = {
  .id = "cloudflare-radar-outages", .collector = "cyber",
  .name = "Cloudflare Radar internet outages (world)",
  .update_interval_sec = 1800, .run = run,
  .category = "cyber", .type = "api", .url = CF_RADAR "/annotations/outages",
  .description = "Every internet-outage annotation Cloudflare Radar published in the last 7 days, "
                 "worldwide: affected countries and ASNs, cause and type, start/end, linked report. "
                 "Country-level, no coordinates. Needs CLOUDFLARE_API_TOKEN (Radar:Read).",
  .free_tier = 1,
};
REGISTER_SOURCE(hz_cf_outages_def)

static const source_def hz_cf_origins_def = {
  .id = "cloudflare-radar-l3-origins", .collector = "cyber",
  .name = "Cloudflare Radar L3 DDoS attack origins (world)",
  .update_interval_sec = 3600, .run = run,
  .category = "cyber", .type = "api", .url = CF_RADAR "/attacks/layer3/top/locations/origin",
  .description = "Daily ranking of the source countries of layer-3 DDoS traffic Cloudflare mitigated, "
                 "with each country's share. Country-level, no coordinates. Needs "
                 "CLOUDFLARE_API_TOKEN (Radar:Read).",
  .free_tier = 1,
};
REGISTER_SOURCE(hz_cf_origins_def)
