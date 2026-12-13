/* collectors/sources/risk_inform_latest.c
 * INFORM Risk Index (European Commission JRC) — the LATEST PUBLISHED edition,
 * every indicator of every country, as INFORM publishes it.
 *
 * Why a second INFORM row. geo-jrc-inform-scores (vsrc_disaster_2.c) pins
 * WorkflowId=468, which the workflows register names "INFORM Risk Mid 2023
 * with Epidemics": a real, frozen edition, kept as it is. A country-risk
 * layer needs the CURRENT edition, and the edition changes twice a year, so a
 * frozen id would go stale silently. This row reads the register first:
 *
 *   1. GET .../InformAPI/workflows/  (every edition, with its publication
 *      flags; ~120 KB) and pick the workflow whose Name begins "INFORM Risk",
 *      is not a back-calculation ("INFORM Risk 2026 - 2024") or a variant
 *      ("… with UCDP"), and has the most recent FlagGnaPublished. Measured
 *      2026-12-09: WorkflowId 515 "INFORM Risk Mid 2026", published
 *      2026-09-02.
 *   2. GET .../InformAPI/countries/Scores/?WorkflowId=<id> — one 8 MB array,
 *      every (Iso3, IndicatorId, IndicatorScore) of that edition, no paging.
 *
 * Every score row is stored whole plus the edition it belongs to (workflow
 * id, name, GNA year, publication date) and the ISO alpha-2 the Iso3 maps to
 * (core/countrygeo); a row whose Iso3 the table does not know keeps
 * country_iso2 null. Identity: workflow + Iso3 + IndicatorId + nodelevel, so an edition's
 * scores are updated in place and the next edition's are new rows beside it.
 * The headline indicators are INFORM (risk, 0-10), HA (hazard & exposure),
 * VU (vulnerability) and CC (lack of coping capacity).
 *
 * Licence: INFORM, European Commission Joint Research Centre — free reuse with
 * attribution ("INFORM Risk Index, European Commission"). */
#include "lib/jocore.h"
#include "source.h"
#include "core/countrygeo.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define INF_ID   "inform-risk-latest"
#define INF_API  "https://drmkc.jrc.ec.europa.eu/inform-index/API/InformAPI"
#define INF_WF   INF_API "/workflows/"
#define INF_SC   INF_API "/countries/Scores/?WorkflowId=%d"

/* The JRC host resets connections intermittently (measured 2026-12-09 from
 * one address: 3 of 6 identical requests a minute apart reset with no
 * response, whatever the User-Agent). A reset is not an answer, so a
 * transport failure (status 0) is asked again, up to three times, a few
 * seconds apart; any HTTP status is final. */
static char *inf_get(const source_ctx *ctx, const char *url, int timeout_ms) {
  for (int attempt = 0; attempt < 3; attempt++) {
    if (attempt) {
      struct timespec ts = { 3 * attempt, 0 };
      nanosleep(&ts, NULL);
    }
    char *b = jo_get_t(ctx, url, NULL, INF_ID, timeout_ms);
    if (b || jo_last_status() != 0) return b;
  }
  return NULL;
}

/* Is this workflow a published main edition of INFORM Risk? */
static int inf_is_edition(const cJSON *w) {
  const char *name = jo_sv(w, "Name");
  const char *pub = jo_sv(w, "FlagGnaPublished");
  if (!name || !pub || !pub[0]) return 0;
  if (strncmp(name, "INFORM Risk ", 12) != 0) return 0;
  if (strstr(name, " - ") || strstr(name, " with ")) return 0;
  return 1;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  char *wbody = inf_get(ctx, INF_WF, 60000);
  if (!wbody) return jo_fail_rc(jo_last_status(), 0);
  cJSON *wf = cJSON_Parse(wbody);
  free(wbody);
  if (!cJSON_IsArray(wf)) { cJSON_Delete(wf); return -1; }
  const cJSON *best = NULL, *w;
  cJSON_ArrayForEach(w, wf) {
    if (!inf_is_edition(w)) continue;
    if (!best || strcmp(jo_sv(w, "FlagGnaPublished"), jo_sv(best, "FlagGnaPublished")) > 0)
      best = w;
  }
  if (!best) {
    fprintf(stderr, "[" INF_ID "] the workflows register lists no published INFORM Risk edition\n");
    cJSON_Delete(wf);
    return -1;
  }
  cJSON *idv = cJSON_GetObjectItem(best, "WorkflowId");
  int wid = cJSON_IsNumber(idv) ? idv->valueint : 0;
  char wname[200], wpub[40];
  snprintf(wname, sizeof wname, "%s", jo_sv(best, "Name"));
  snprintf(wpub, sizeof wpub, "%s", jo_sv(best, "FlagGnaPublished"));
  cJSON *gy = cJSON_GetObjectItem(best, "GNAYear");
  int gna_year = cJSON_IsNumber(gy) ? gy->valueint : 0;
  cJSON_Delete(wf);
  if (wid <= 0) return -1;

  char url[200];
  snprintf(url, sizeof url, INF_SC, wid);
  char *sbody = inf_get(ctx, url, 180000);
  if (!sbody) return jo_fail_rc(jo_last_status(), 0);
  cJSON *rows = cJSON_Parse(sbody);
  free(sbody);
  if (!cJSON_IsArray(rows) || cJSON_GetArraySize(rows) == 0) {
    cJSON_Delete(rows);
    fprintf(stderr, "[" INF_ID "] workflow %d: scores body is not a non-empty array\n", wid);
    return -1;
  }
  char pub_iso[40];
  snprintf(pub_iso, sizeof pub_iso, "%.19sZ", wpub);
  int emitted = 0, total = 0;
  cJSON *r;
  cJSON_ArrayForEach(r, rows) {
    total++;
    const char *iso3 = jo_sv(r, "Iso3"), *ind = jo_sv(r, "IndicatorId");
    if (!iso3 || !ind) continue;
    cJSON *p = cJSON_Duplicate(r, 1);
    const char *cc = countrygeo_from_a3(iso3);
    if (cc) cJSON_AddStringToObject(p, "country_iso2", cc);
    else cJSON_AddNullToObject(p, "country_iso2");
    cJSON_AddNumberToObject(p, "workflow_id", wid);
    cJSON_AddStringToObject(p, "workflow_name", wname);
    cJSON_AddStringToObject(p, "workflow_published", wpub);
    if (gna_year) cJSON_AddNumberToObject(p, "gna_year", gna_year);
    cJSON_AddStringToObject(p, "endpoint", url);
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    cJSON *sc = cJSON_GetObjectItem(r, "IndicatorScore");
    char key[160], title[256];
    cJSON *nl = cJSON_GetObjectItem(r, "nodelevel");
    /* nodelevel is part of the identity: INFORM publishes 147 indicators
     * (e.g. POP.EXP.ZOON.CCHF-REL) at two tree levels with the same id
     * (measured on workflow 515: 49,808 rows, 49,661 distinct Iso3+id). */
    snprintf(key, sizeof key, "inform|%d|%s|%s|L%d", wid, iso3, ind,
             cJSON_IsNumber(nl) ? nl->valueint : -1);
    if (cJSON_IsNumber(sc))
      snprintf(title, sizeof title, "%s %s %s = %g", wname, iso3, ind, sc->valuedouble);
    else
      snprintf(title, sizeof title, "%s %s %s (no score)", wname, iso3, ind);
    intel_item it = {0};
    it.remote_key = key;
    it.title = title;
    it.link = "https://drmkc.jrc.ec.europa.eu/inform-index";
    it.lang = "en";
    it.published_at = pub_iso;
    it.record_type = "inform-risk-score";
    it.properties_json = pj;
    it.tags_json = "[\"inform\",\"risk\",\"jrc\",\"country-risk\"]";
    if (sink->emit(sink, &it) >= 0) emitted++;
    free(pj);
  }
  cJSON_Delete(rows);
  fprintf(stderr, "[" INF_ID "] workflow %d (%s): emitted %d of %d\n", wid, wname, emitted, total);
  return 0;
}

static const source_def risk_inform_latest_def = {
  .id = INF_ID, .collector = "intelligence",
  .name = "INFORM Risk Index — latest published edition",
  .name_ja = "INFORM リスク指数（最新版）",
  .update_interval_sec = 604800, .run = run,
  .category = "safety", .type = "api", .url = INF_WF,
  .description = "Every indicator score of every country in the most recently published INFORM "
                 "Risk edition (EC JRC), the edition resolved from INFORM's own workflows "
                 "register on each run: overall risk, hazard & exposure, vulnerability and lack "
                 "of coping capacity with all their components, 0-10.",
  .license = "INFORM Risk Index, European Commission JRC — reuse with attribution.",
  .free_tier = 1,
};
REGISTER_SOURCE(risk_inform_latest_def)
