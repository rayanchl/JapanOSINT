/* collectors/osint/sources/breach_checker.c
 * OSINT service — BREACH_CHECKER. On-demand (interval 0); ctx->entity = email.
 * Upstream: HIBP API v3 breachedaccount endpoint, key-gated on HIBP_API_KEY.
 *
 * PER-RECORD EMIT:
 *   - With HIBP_API_KEY and a 200 + non-empty array: emit ONE item per breach
 *     (remote_key="breach:<name>:<account>", body=real name/domain/date/
 *     PwnCount).
 *   - 404 is HIBP's documented "account not in any breach": no record, rc 0
 *     (the honest empty).
 *   - A transport failure, 401/403/429/5xx, or a 200 that is not a JSON
 *     array is a REFUSED or FAILED lookup: no record and rc -1, so the
 *     dispatcher stores the fetch-failure disclosure. It used to return 0,
 *     which read exactly like "not breached" (audit 2026-12-12).
 *   - Without HIBP_API_KEY the request is not issued: needs-credential notice.
 *   Never fabricate. */
#include "lib/jocore.h"
#include "source.h"
#include "social_fuse.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "_credential_notice.inc"  /* key gates file a needs-credential notice */

/* Emit one intel row for a single HIBP breach. Returns 1 if emitted. */
static int emit_breach(intel_sink *sink, const char *account, cJSON *b) {
  cJSON *nm = cJSON_GetObjectItem(b, "Name");
  if (!(nm && cJSON_IsString(nm))) return 0;

  cJSON *body = cJSON_CreateObject();
  cJSON_AddStringToObject(body, "account", account);
  cJSON_AddStringToObject(body, "name", nm->valuestring);
  cJSON *dom = cJSON_GetObjectItem(b, "Domain");
  if (dom && cJSON_IsString(dom)) cJSON_AddStringToObject(body, "domain", dom->valuestring);
  cJSON *bd = cJSON_GetObjectItem(b, "BreachDate");
  if (bd && cJSON_IsString(bd)) cJSON_AddStringToObject(body, "date", bd->valuestring);
  cJSON *pc = cJSON_GetObjectItem(b, "PwnCount");
  if (pc && cJSON_IsNumber(pc))
    cJSON_AddNumberToObject(body, "accounts_affected", (int)pc->valuedouble);
  cJSON *title_j = cJSON_GetObjectItem(b, "Title");
  if (title_j && cJSON_IsString(title_j))
    cJSON_AddStringToObject(body, "title", title_j->valuestring);
  char *bj = cJSON_PrintUnformatted(body);

  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", "BREACH_CHECKER");
  cJSON_AddStringToObject(props, "account", account);
  cJSON_AddStringToObject(props, "breach", nm->valuestring);
  cJSON_AddBoolToObject(props, "success", 1);
  jo_props_absorb(props, bj); char *pj = cJSON_PrintUnformatted(props);

  char rk[400], title[400];
  snprintf(rk, sizeof rk, "breach:%s:%s", nm->valuestring, account);
  snprintf(title, sizeof title, "%s — %s",
           (title_j && cJSON_IsString(title_j)) ? title_j->valuestring : nm->valuestring,
           account);

  intel_item it = {0};
  it.remote_key      = rk;
  it.title           = title;
  it.body = bj;
  it.summary         = (dom && cJSON_IsString(dom)) ? dom->valuestring : nm->valuestring;
  it.published_at    = (bd && cJSON_IsString(bd)) ? bd->valuestring : NULL;
  it.record_type     = "osint_service_result";
  it.properties_json = pj;
  it.tags_json       = "[\"osint-search\",\"BREACH_CHECKER\"]";
  int rc = sink->emit(sink, &it);

  free(bj); free(pj);
  cJSON_Delete(body); cJSON_Delete(props);
  return rc >= 0 ? 1 : 0;
}

/* What one HIBP reply means. Split from the fetch so it is tested without a
 * network (tests/unit/test_breach_checker.c).
 *   returns  >=0  records emitted (0 with a 404 = HIBP said "not found")
 *            -1   the lookup was refused or failed; nothing is known */
static int breach_answer(intel_sink *sink, const char *email, int hc, long status,
                         const char *body) {
  if (hc != 0) return -1;                       /* transport failure */
  if (status == 404) return 0;                  /* documented: no breach for this account */
  if (status != 200 || !body) return -1;        /* 401/403/429/5xx: refused, not "clean" */
  cJSON *j = cJSON_Parse(body);
  if (!j || !cJSON_IsArray(j)) { if (j) cJSON_Delete(j); return -1; }   /* a 200 that is not the feed */
  int n = cJSON_GetArraySize(j), emitted = 0;
  for (int i = 0; i < n; i++) emitted += emit_breach(sink, email, cJSON_GetArrayItem(j, i));
  cJSON_Delete(j);
  return emitted;
}

/* This lookup is one leg of the SOCIAL_EMAIL fusion, which stores records
 * from its other legs and returns 0, so the dispatcher's own "stored nothing"
 * disclosure never fires for a refused HIBP call. The leg therefore files its
 * own `collector-fetch-failure`, upsert-keyed on (source, entity) as the
 * scheduler's is. It states only what the request exposed: the host, whether
 * it answered, and the status it gave (omitted when there was none). */
static void breach_disclose_failure(intel_sink *sink, const source_ctx *ctx,
                                    const char *email, int hc, long status) {
  if (!sink || !sink->emit) return;
  const char *sid = ctx->source_id ? ctx->source_id : "BREACH_CHECKER";
  cJSON *p = cJSON_CreateObject();
  cJSON_AddStringToObject(p, "status", "fetch_failed");
  cJSON_AddStringToObject(p, "source_id", sid);
  cJSON_AddStringToObject(p, "upstream", "haveibeenpwned.com breachedaccount");
  cJSON_AddStringToObject(p, "entity", email);
  if (hc == 0 && status > 0) cJSON_AddNumberToObject(p, "http_status", (double)status);
  cJSON_AddStringToObject(p, "outcome",
    hc != 0 ? "transport failure: no HTTP answer"
            : status == 200 ? "HTTP 200 whose body is not the breach list"
                            : "refused: not a 200 and not HIBP's 404 \"not found\"");
  cJSON_AddStringToObject(p, "meaning",
    "the breach status of this account was NOT obtained; this is not a "
    "\"no breaches\" result");
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);
  char key[400], title[256];
  snprintf(key, sizeof key, "%.150s|fetch-failure:hibp:%.200s", sid, email);
  if (hc != 0)
    snprintf(title, sizeof title, "HIBP breach lookup failed: no HTTP answer");
  else
    snprintf(title, sizeof title, "HIBP breach lookup not obtained: HTTP %ld", status);
  intel_item note = {0};
  note.remote_key      = key;
  note.title           = title;
  note.lang            = "en";
  note.record_type     = "collector-fetch-failure";
  note.sub_source_id   = "BREACH_CHECKER";
  note.properties_json = pj ? pj : "{}";
  note.tags_json       = "[\"osint-search\",\"fetch-failure\"]";
  sink->emit(sink, &note);
  free(pj);
}

int jo_breach_checker_run(const source_ctx *ctx, intel_sink *sink) {
  const char *email = ctx->entity;
  if (!email || !*email) return 0;

  /* Key-gated: without HIBP_API_KEY, emit nothing (HIBP 401s anyway). */
  const char *key = jo_getenv("HIBP_API_KEY");
  if (!key || !*key) {
    fprintf(stderr, "[BREACH_CHECKER] gated (no HIBP_API_KEY)\n");
    return jo_needs_credential(sink, ctx->source_id ? ctx->source_id : "BREACH_CHECKER", "BREACH_CHECKER", (const char *const[]){"HIBP_API_KEY", NULL}, NULL, NULL);
  }

  char enc[256];
  jo_uri_encode_buf(email, enc, sizeof enc);
  char url[512];
  snprintf(url, sizeof url,
    "https://haveibeenpwned.com/api/v3/breachedaccount/%s?truncateResponse=false",
    enc);

  char keybuf[256];
  snprintf(keybuf, sizeof keybuf, "hibp-api-key: %s", key);
  const char *headers[3] = {
    keybuf, NULL
  };

  http_response hr = {0};
  int hc = http_request(ctx->http, "GET", url, headers, NULL, 0, 15000, 1, &hr);
  int rc = breach_answer(sink, email, hc, hr.status, hr.body);
  if (rc < 0) breach_disclose_failure(sink, ctx, email, hc, hr.status);
  http_response_free(&hr);
  /* A status, not a count (core/scheduler.c reads rc != 0 as an error). */
  return rc < 0 ? -1 : 0;
}

/* Fused into SOCIAL_EMAIL — exposed via social_fuse.h as jo_breach_checker_run. */
