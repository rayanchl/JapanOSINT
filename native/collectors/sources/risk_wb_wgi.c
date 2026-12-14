/* collectors/sources/risk_wb_wgi.c
 * World Bank Worldwide Governance Indicators (WGI) — the six governance
 * ESTIMATES (approx. -2.5 weak … +2.5 strong) for every economy and every
 * year the World Bank publishes, from the Indicators API, source 3.
 *
 *   https://api.worldbank.org/v2/country/all/indicator/<code>?source=3
 *       &format=json&per_page=20000&page=N
 *   codes (measured 2026-12-09; the pre-2024 "PV.EST" spelling now answers
 *   "Invalid value"): GOV_WGI_VA.EST voice & accountability,
 *   GOV_WGI_PV.EST political stability & absence of violence/terrorism,
 *   GOV_WGI_GE.EST government effectiveness, GOV_WGI_RQ.EST regulatory
 *   quality, GOV_WGI_RL.EST rule of law, GOV_WGI_CC.EST control of corruption.
 *   The envelope is [ {page,pages,per_page,total,lastupdated}, [rows] ]; the
 *   walk reads every page the envelope declares.
 *
 * Each (indicator, economy, year) row is stored as published — a null value
 * (not estimated that year) included — with the ISO alpha-2 its
 * countryiso3code maps to (null where the API gives no ISO code, as it does
 * for Anguilla or the Cook Islands) and the API's lastupdated date.
 *
 * Licence: World Bank, CC BY 4.0 (Kaufmann & Kraay, WGI). */
#include "lib/jocore.h"
#include "source.h"
#include "core/countrygeo.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WGI_ID   "wb-wgi-governance"
#define WGI_BASE "https://api.worldbank.org/v2/country/all/indicator/"
#define WGI_PAGE_CEILING 50

static const char *const WGI_CODES[] = {
  "GOV_WGI_VA.EST", "GOV_WGI_PV.EST", "GOV_WGI_GE.EST",
  "GOV_WGI_RQ.EST", "GOV_WGI_RL.EST", "GOV_WGI_CC.EST", NULL };

static int wgi_page(intel_sink *sink, cJSON *rows, const char *updated, const char *url) {
  int n = 0;
  cJSON *r;
  cJSON_ArrayForEach(r, rows) {
    cJSON *ind = cJSON_GetObjectItem(r, "indicator");
    cJSON *ctry = cJSON_GetObjectItem(r, "country");
    const char *code = ind ? jo_sv(ind, "id") : NULL;
    const char *iname = ind ? jo_sv(ind, "value") : NULL;
    const char *cname = ctry ? jo_sv(ctry, "value") : NULL;
    const char *iso3 = jo_sv(r, "countryiso3code");
    const char *year = jo_sv(r, "date");
    if (!code || !year || (!cname && !iso3)) continue;
    cJSON *p = cJSON_Duplicate(r, 1);
    const char *cc = (iso3 && iso3[0]) ? countrygeo_from_a3(iso3) : NULL;
    if (cc) cJSON_AddStringToObject(p, "country_iso2", cc);
    else cJSON_AddNullToObject(p, "country_iso2");
    if (updated) cJSON_AddStringToObject(p, "lastupdated", updated);
    cJSON_AddStringToObject(p, "endpoint", url);
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    cJSON *v = cJSON_GetObjectItem(r, "value");
    char key[200], title[320], pub[32];
    snprintf(key, sizeof key, "wgi|%s|%s|%s", code, (iso3 && iso3[0]) ? iso3 : cname, year);
    if (cJSON_IsNumber(v))
      snprintf(title, sizeof title, "%s %s %s = %.3f", cname ? cname : iso3, year,
               iname ? iname : code, v->valuedouble);
    else
      snprintf(title, sizeof title, "%s %s %s (not estimated)", cname ? cname : iso3, year,
               iname ? iname : code);
    snprintf(pub, sizeof pub, "%.4s-12-31T00:00:00Z", year);
    intel_item it = {0};
    it.remote_key = key;
    it.title = title;
    it.link = "https://www.worldbank.org/en/publication/worldwide-governance-indicators";
    it.lang = "en";
    it.published_at = pub;
    it.record_type = "wgi-estimate";
    it.properties_json = pj;
    it.tags_json = "[\"world-bank\",\"wgi\",\"governance\",\"country-risk\"]";
    if (sink->emit(sink, &it) >= 0) n++;
    free(pj);
  }
  return n;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int total = 0, failed = 0;
  for (int i = 0; WGI_CODES[i]; i++) {
    int pages = 1, got = 0;
    for (int page = 1; page <= pages && page <= WGI_PAGE_CEILING; page++) {
      char url[300];
      snprintf(url, sizeof url, WGI_BASE "%s?source=3&format=json&per_page=20000&page=%d", /* exhaustive-ok: per_page is the page size; the walk reads every page the envelope declares */
               WGI_CODES[i], page);
      char *body = jo_get_t(ctx, url, NULL, WGI_ID, 60000);
      cJSON *doc = body ? cJSON_Parse(body) : NULL;
      free(body);
      cJSON *meta = cJSON_IsArray(doc) ? cJSON_GetArrayItem(doc, 0) : NULL; /* exhaustive-ok: the envelope is [meta, rows]; element 1 (every row) is read below */
      cJSON *rows = cJSON_IsArray(doc) ? cJSON_GetArrayItem(doc, 1) : NULL;
      if (!cJSON_IsObject(meta) || !cJSON_IsArray(rows) || cJSON_GetObjectItem(meta, "message")) {
        fprintf(stderr, "[" WGI_ID "] %s page %d: not a data envelope (status %ld)\n",
                WGI_CODES[i], page, jo_last_status());
        cJSON_Delete(doc);
        failed++;
        if (got > 0)
          jo_trunc_notice_scoped(sink, WGI_ID, WGI_CODES[i], url, got, -1,
                                 "a later page of this indicator failed",
                                 "the next run re-reads the indicator");
        break;
      }
      cJSON *pg = cJSON_GetObjectItem(meta, "pages");
      if (cJSON_IsNumber(pg)) pages = pg->valueint;
      if (pages > WGI_PAGE_CEILING && page == 1)
        jo_trunc_notice_scoped(sink, WGI_ID, WGI_CODES[i], url, 0, -1,
                               "the indicator declares more pages than one run reads",
                               "raise WGI_PAGE_CEILING in risk_wb_wgi.c");
      int n = wgi_page(sink, rows, jo_sv(meta, "lastupdated"), url);
      got += n;
      cJSON_Delete(doc);
    }
    total += got;
  }
  fprintf(stderr, "[" WGI_ID "] emitted %d (%d indicator walks failed)\n", total, failed);
  return (failed && total == 0) ? -1 : 0;
}

static const source_def risk_wb_wgi_def = {
  .id = WGI_ID, .collector = "intelligence",
  .name = "World Bank Worldwide Governance Indicators — six estimates, every year",
  .name_ja = "世界銀行 世界ガバナンス指標",
  .update_interval_sec = 604800, .run = run,
  .category = "safety", .type = "api", .url = WGI_BASE "GOV_WGI_PV.EST?source=3&format=json",
  .description = "The six WGI governance estimates (voice & accountability, political stability "
                 "& absence of violence, government effectiveness, regulatory quality, rule of "
                 "law, control of corruption) for every economy and year the World Bank "
                 "publishes, as published, with the API's last-updated date.",
  .license = "World Bank, CC BY 4.0.",
  .free_tier = 1,
};
REGISTER_SOURCE(risk_wb_wgi_def)
