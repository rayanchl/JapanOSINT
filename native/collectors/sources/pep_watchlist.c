/* collectors/osint/sources/pep_watchlist.c — PEP / sanctions-watchlist OSINT,
 * ported from OSINTsaas sanctions_check.c (handle_pep_check / handle_watchlist_check)
 * onto the JapanOSINT source ABI.
 *
 *   PEP_CHECK           — politically-exposed-person screening
 *   WATCHLIST_CHECK_NEW — sanctions / watchlist screening
 *
 * Backed by OpenSanctions (api.opensanctions.org), which requires an API key —
 * gates on OPENSANCTIONS_API_KEY and files a needs-credential notice without
 * it. Results are the real matched entities, whole. jo_opensanctions_search()
 * below is also SANCTIONS_CHECK's and OPENSANCTIONS' implementation. */
#include "lib/jocore.h"
#include "source.h"
#include "core/httpclient.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "_credential_notice.inc"  /* key gates file a needs-credential notice */

/* THE ONE OpenSanctions /search/default reading (audit 2026-12-07,
 * docs/osintsaas-port-audit-2026-12-07.tsv). Four registered rows asked this
 * endpoint the same question through three copies of the code:
 * WATCHLIST_CHECK_NEW and PEP_CHECK (here), SANCTIONS_CHECK
 * (sanctions_check.c, a port of OSINTsaas's screen) and OPENSANCTIONS
 * (sanctions_world2.c). Two of the copies called it with NO key, which the API
 * has refused since 2026-07 (401 "No API key provided"), and every copy
 * returned 0 on a failed fetch — so a screen that reached no list read exactly
 * like a screen that found no match. That is the OSINTsaas defect its AUDIT.md
 * §0g names (SANCTIONS_CHECK said CLEAR without reaching a list); here it was
 * `error=no_data`, which the dispatcher treats the same way.
 *
 * Now, for all four ids:
 *   - no OPENSANCTIONS_API_KEY: one needs-credential notice, no request;
 *   - a refused or broken fetch: -1 (not obtained), never 0;
 *   - every match is a record carrying the whole result object (rule 2),
 *     keyed on the OpenSanctions entity id, every page walked to `total`;
 *   - 0 only when the API answered and matched nothing.
 * `extra` narrows the query (PEP_CHECK: "&topics=role.pep").
 * Pinned by tests/unit/test_pep_watchlist.c. */
#define OS_PAGE 100
#define OS_MAX_PAGES 10   /* exhaustive-ok: a name search past 1,000 matches is disclosed, not walked */

static int os_emit(intel_sink *sink, const cJSON *r, const char *entity,
                   const char *service) {
  const char *id = jo_sv(r, "id");
  const char *cap = jo_sv(r, "caption");
  if (!id && !cap) return 0;
  cJSON *out = cJSON_Duplicate(r, 1);
  cJSON_AddStringToObject(out, "source", "api.opensanctions.org");
  char *bj = cJSON_PrintUnformatted(out);
  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", service);
  cJSON_AddStringToObject(props, "entity", entity);
  if (id) cJSON_AddStringToObject(props, "os_id", id);
  jo_props_absorb(props, bj);
  char *pj = cJSON_PrintUnformatted(props);
  char rk[400], title[400], tags[128], link[300] = "";
  snprintf(rk, sizeof rk, "sanc:%s", id ? id : cap);
  snprintf(title, sizeof title, "%s — %s", service, cap ? cap : id);
  snprintf(tags, sizeof tags, "[\"osint-search\",\"%s\"]", service);
  if (id) snprintf(link, sizeof link, "https://www.opensanctions.org/entities/%s/", id);
  intel_item it = {0};
  it.remote_key = rk; it.title = title; it.body = bj;
  it.summary = jo_sv(r, "schema");
  it.link = link[0] ? link : NULL; it.lang = "en";
  it.record_type = "sanctions-entity"; it.properties_json = pj; it.tags_json = tags;
  int rc = sink->emit(sink, &it);
  free(bj); free(pj); cJSON_Delete(out); cJSON_Delete(props);
  return rc >= 0 ? 1 : 0;
}

/* The answer's declared total: {"total":{"value":N,"relation":"eq"}} (or a
 * bare number). -1 when it declares none. */
static long os_total(const cJSON *j) {
  const cJSON *t = cJSON_GetObjectItem(j, "total");
  if (cJSON_IsNumber(t)) return (long)t->valuedouble;
  const cJSON *v = t ? cJSON_GetObjectItem(t, "value") : NULL;
  return cJSON_IsNumber(v) ? (long)v->valuedouble : -1;
}

int jo_opensanctions_search(const source_ctx *ctx, intel_sink *sink,
                            const char *service, const char *extra) {
  const char *entity = ctx->entity;
  if (!entity || !*entity) return 0;
  const char *key = jo_env("OPENSANCTIONS_API_KEY");
  if (!key) {
    /* SAY so: a gated screen must never read as "screened and clean". */
    return jo_needs_credential(sink, service, "OpenSanctions",
                               (const char *const[]){"OPENSANCTIONS_API_KEY", NULL},
                               "https://api.opensanctions.org/search/default",
                               "API key from opensanctions.org (free for non-commercial use)");
  }
  char enc[512]; jo_urlencode_buf(entity, enc, sizeof enc);
  char auth[200]; snprintf(auth, sizeof auth, "Authorization: ApiKey %s", key);
  const char *hdrs[] = { "Accept: application/json", auth, NULL };
  int emitted = 0, page;
  long total = -1, st = 0, seen = 0;
  for (page = 0; page < OS_MAX_PAGES; page++) {
    char url[900];
    snprintf(url, sizeof url,
      "https://api.opensanctions.org/search/default?q=%s%s&limit=%d&offset=%d",
      enc, extra ? extra : "", OS_PAGE, page * OS_PAGE);
    char *body = jo_get_st(ctx, url, hdrs, service, &st);
    if (!body) {
      if (page == 0) return jo_fail_rc(st, 0);   /* reached no list: not obtained */
      break;
    }
    cJSON *j = cJSON_Parse(body);
    free(body);
    const cJSON *res = j ? cJSON_GetObjectItem(j, "results") : NULL;
    if (!cJSON_IsArray(res)) {                    /* an answer that is not one */
      cJSON_Delete(j);
      if (page == 0) return -1;
      break;
    }
    if (page == 0) total = os_total(j);
    int n = cJSON_GetArraySize(res);
    const cJSON *r;
    cJSON_ArrayForEach(r, res) emitted += os_emit(sink, r, entity, service);
    seen += n;
    cJSON_Delete(j);
    if (n < OS_PAGE || (total >= 0 && seen >= total)) { total = total < 0 ? seen : total; break; }
  }
  if (total < 0 || seen < total) {
    char scope[140]; snprintf(scope, sizeof scope, "os-search:%.120s", entity);
    jo_trunc_notice_scoped(sink, service, scope, "api.opensanctions.org/search/default",
                           seen, total,
                           page >= OS_MAX_PAGES ? "the search matched more than the page walk reads"
                                                : "a later page of the search failed",
                           page >= OS_MAX_PAGES ? "narrow the name, or raise OS_MAX_PAGES in pep_watchlist.c"
                                                : "re-run the query");
  }
  fprintf(stderr, "[%s] %d matches stored\n", service, emitted);
  return 0;
}

/* AUDIT 2026-07-31: these used to return opensanctions()'s emitted-row count.
 * core/scheduler.c does `status = rc == 0 ? "ok" : "error"` and feeds any
 * non-zero rc to anomaly_detect(), so a screening run that actually MATCHED a
 * PEP was recorded as an errored run — the exact opposite of the truth.
 * run() is a status code, not a count. */
static int run_pep(const source_ctx *ctx, intel_sink *sink) {
  if (!ctx->entity || !*ctx->entity) return 0;
  return jo_opensanctions_search(ctx, sink, "PEP_CHECK", "&topics=role.pep");
}
static int run_watchlist(const source_ctx *ctx, intel_sink *sink) {
  if (!ctx->entity || !*ctx->entity) return 0;
  return jo_opensanctions_search(ctx, sink, "WATCHLIST_CHECK_NEW", NULL);
}

static const source_def pep_def = {
  .id = "PEP_CHECK", .collector = "osint_" "investigation", .name = "PEP Check", .run = run_pep,
  .category = "investigation", .type = "api", .url = "https://api.opensanctions.org/",
  .description = "Politically-exposed-person screening via OpenSanctions (requires OPENSANCTIONS_API_KEY).",
  .free_tier = 0,
};
REGISTER_SOURCE(pep_def)

static const source_def watchlist_def = {
  .id = "WATCHLIST_CHECK_NEW", .collector = "osint_" "investigation", .name = "Watchlist Check", .run = run_watchlist,
  .category = "investigation", .type = "api", .url = "https://api.opensanctions.org/",
  .description = "Sanctions / watchlist screening via OpenSanctions (requires OPENSANCTIONS_API_KEY).",
  .free_tier = 0,
};
REGISTER_SOURCE(watchlist_def)

/* Folded into PERSON_SEARCH (people_finder.c) while still registered standalone
 * as PEP_CHECK / WATCHLIST_CHECK_NEW — these expose the run entry points. */
int jo_pep_run(const source_ctx *ctx, intel_sink *sink) { return run_pep(ctx, sink); }
int jo_watchlist_run(const source_ctx *ctx, intel_sink *sink) { return run_watchlist(ctx, sink); }
