/* collectors/osint/sources/phone_intel.c — phone-number OSINT, ported from
 * OSINTsaas osint_tools/phone_intel.c onto the JapanOSINT source ABI.
 *
 * Registers three entity-pivot services on a phone number, all one NumVerify
 * call (apilayer.net/api/validate, NUMVERIFY_API_KEY or NUMVERIFY_KEY):
 *   PHONE_LOOKUP     — everything NumVerify returned for the number
 *   CARRIER_LOOKUP   — its carrier / line_type
 *   PHONE_REPUTATION — its valid / line_type
 *
 * Owner's decision 2026-12-12: a collector reports what the upstream stated
 * and does not judge itself. The port also checked the input against its own
 * E.164 prefix/length table and stored that as a lookup result (with a
 * locally derived "risk: high (invalid/unallocated number)", and a
 * mobile/landline guess standing in for NumVerify's line_type). That table and
 * every verdict computed from it are removed. What is left:
 *   - no key: a needs-credential notice, NO record, no request;
 *   - NumVerify refused or failed (transport, non-200, `success:false`): no
 *     record, rc -1, so the dispatcher stores the fetch-failure disclosure;
 *   - NumVerify answered: one record carrying its fields as it gave them. */
#include "source.h"
#include "core/httpclient.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "lib/jocore.h"
#include "_credential_notice.inc"

/* Digits-only (keep leading +) into out (>=32). */
static void normalize_phone(const char *phone, char *out, size_t cap) {
  size_t j = 0; int plus = phone && phone[0] == '+';
  if (plus && j < cap - 1) out[j++] = '+';
  for (size_t i = plus ? 1 : 0; phone && phone[i] && j < cap - 1; i++)
    if (isdigit((unsigned char)phone[i])) out[j++] = phone[i];
  out[j] = 0;
}

/* One NumVerify reply -> the fields it stated, or NULL when the reply is not
 * an answer about the number: not JSON, or `success:false` (NumVerify's
 * envelope for an invalid key, an exhausted quota, a rate limit). Split from
 * the fetch so it is tested without a network (tests/unit/test_phone_intel.c). */
static cJSON *numverify_answer(const char *body) {
  cJSON *j = body ? cJSON_Parse(body) : NULL;
  if (!cJSON_IsObject(j)) { if (j) cJSON_Delete(j); return NULL; }
  cJSON *succ = cJSON_GetObjectItem(j, "success");
  if (cJSON_IsBool(succ) && !cJSON_IsTrue(succ)) { cJSON_Delete(j); return NULL; }
  /* An answer about a number always carries `valid`; a body without it is
   * some other document and not a reading of this number. */
  if (!cJSON_IsBool(cJSON_GetObjectItem(j, "valid"))) { cJSON_Delete(j); return NULL; }
  cJSON *r = cJSON_CreateObject();
  cJSON_AddStringToObject(r, "source", "numverify.com");
  struct { const char *src, *dst; } map[] = {
    {"valid", "valid"}, {"number", "number"}, {"local_format", "local_format"},
    {"international_format", "international_format"},
    {"country_prefix", "country_prefix"}, {"country_code", "country_code"},
    {"country_name", "country"},
    {"location", "location"}, {"carrier", "carrier"}, {"line_type", "line_type"}, {NULL, NULL}
  };
  for (int i = 0; map[i].src; i++) {
    cJSON *v = cJSON_GetObjectItem(j, map[i].src);
    if (!v) continue;
    if (cJSON_IsBool(v)) cJSON_AddBoolToObject(r, map[i].dst, cJSON_IsTrue(v));
    else if (cJSON_IsString(v) && v->valuestring && *v->valuestring)
      cJSON_AddStringToObject(r, map[i].dst, v->valuestring);
  }
  cJSON_Delete(j);
  return r;
}

/* NumVerify enrichment. NULL when the call was refused or failed. */
static cJSON *query_numverify(http_client *http, const char *key, const char *norm) {
  /* The port sent the key over plain http:// (audit 2026-12-07); it now uses
   * https as NUMVERIFY_PHONE (contact_world.c) does. */
  const char *num = norm[0] == '+' ? norm + 1 : norm;
  char url[512];
  snprintf(url, sizeof url,
           "https://apilayer.net/api/validate?access_key=%s&number=%s&format=1", key, num);
  http_response hr = {0};
  if (http_request(http, "GET", url, NULL, NULL, 0, 10000, 2, &hr) != 0 ||
      hr.status != 200 || !hr.body) { http_response_free(&hr); return NULL; }
  cJSON *r = numverify_answer(hr.body);
  http_response_free(&hr);
  return r;
}

/* Store what NumVerify stated. mode: 0=lookup, 1=carrier, 2=reputation.
 * Takes ownership of `nv`. */
static int phone_emit(intel_sink *sink, const char *service, const char *tags, int mode,
                      const char *phone, const char *norm, cJSON *nv) {
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "service", service);
  cJSON_AddStringToObject(data, "entity", phone);
  /* The focus rows lift NumVerify's own fields to the top level, unchanged. */
  static const char *const CARRIER[] = { "carrier", "line_type", NULL };
  static const char *const REPUTE[]  = { "valid", "line_type", NULL };
  const char *const *lift = mode == 1 ? CARRIER : mode == 2 ? REPUTE : NULL;
  for (int i = 0; lift && lift[i]; i++) {
    cJSON *v = cJSON_GetObjectItem(nv, lift[i]);
    if (v) cJSON_AddItemToObject(data, lift[i], cJSON_Duplicate(v, 1));
  }
  cJSON_AddItemToObject(data, "numverify", nv);

  char *bj = cJSON_PrintUnformatted(data);
  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", service);
  cJSON_AddStringToObject(props, "entity", phone);
  char *pj = cJSON_PrintUnformatted(props);

  char rk[160], title[200];
  snprintf(rk, sizeof rk, "phone:%s:%s", service, norm);
  snprintf(title, sizeof title, "%s — %s", service, phone);

  intel_item it = {0};
  it.remote_key = rk;
  it.title = title;
  it.body = bj;
  it.summary = service;
  it.record_type = "osint_service_result";
  it.properties_json = pj;
  it.tags_json = tags;
  int rc = sink->emit(sink, &it);

  free(bj); free(pj);
  cJSON_Delete(data); cJSON_Delete(props);
  /* run() is a STATUS code, not a row count: core/scheduler.c does
   * `status = rc == 0 ? "ok" : "error"`. Returning 1 here marked every
   * successful lookup as an errored run. */
  return rc >= 0 ? 0 : -1;
}

static int phone_run(const source_ctx *ctx, intel_sink *sink,
                     const char *service, const char *tags, int mode) {
  const char *phone = ctx->entity;
  if (!phone || !*phone) return 0;
  /* Digits and phone punctuation only. normalize_phone() keeps the digits of
   * anything, so CVE-2021-44228 became +202144228 (Egypt) and a pair of
   * coordinates a 13-digit number, each answered with success=1 (pivot sweep
   * 2026-12-04, finding D; tests/unit/test_digit_pivots.c). */
  for (const char *p = phone; *p; p++)
    if (!isdigit((unsigned char)*p) && !strchr("+ -().", *p)) return 0;
  char norm[32]; normalize_phone(phone, norm, sizeof norm);
  size_t digit_count = strlen(norm) - (norm[0] == '+' ? 1 : 0);
  if (digit_count < 7 || digit_count > 15) return 0;  /* not a phone → honest empty */

  /* NUMVERIFY_KEY is the name NUMVERIFY_PHONE (contact_world.c) reads for the
   * same call; either is accepted. No key: the upstream is not called and
   * nothing is stored about the number. */
  const char *key = jo_getenv("NUMVERIFY_API_KEY");
  if (!key || !*key) key = jo_getenv("NUMVERIFY_KEY");
  if (!key || !*key)
    return jo_needs_credential(sink, service, "NumVerify",
                               (const char *const[]){"NUMVERIFY_API_KEY", "NUMVERIFY_KEY", NULL},
                               "https://apilayer.net/api/validate", NULL);

  cJSON *nv = query_numverify(ctx->http, key, norm);
  if (!nv) return -1;                    /* refused or failed: not an empty */
  return phone_emit(sink, service, tags, mode, phone, norm, nv);
}

static int run_lookup(const source_ctx *ctx, intel_sink *sink) {
  return phone_run(ctx, sink, "PHONE_LOOKUP",
                   "[\"osint-search\",\"PHONE_LOOKUP\"]", 0);
}
static int run_carrier(const source_ctx *ctx, intel_sink *sink) {
  return phone_run(ctx, sink, "CARRIER_LOOKUP",
                   "[\"osint-search\",\"CARRIER_LOOKUP\"]", 1);
}
static int run_reputation(const source_ctx *ctx, intel_sink *sink) {
  return phone_run(ctx, sink, "PHONE_REPUTATION",
                   "[\"osint-search\",\"PHONE_REPUTATION\"]", 2);
}

static const source_def phone_lookup_def = {
  .id = "PHONE_LOOKUP", .collector = "osint_" "investigation",
  .name = "Phone Lookup", .run = run_lookup,
  .category = "investigation", .type = "api", .url = "http://apilayer.net/",
  .description = "E.164 phone validation, country/region, carrier & line type (NumVerify).",
  .free_tier = 1,
};
REGISTER_SOURCE(phone_lookup_def)

static const source_def carrier_lookup_def = {
  .id = "CARRIER_LOOKUP", .collector = "osint_" "investigation",
  .name = "Carrier Lookup", .run = run_carrier,
  .category = "investigation", .type = "api", .url = "http://apilayer.net/",
  .description = "Phone carrier and line-type identification (NumVerify).",
  .free_tier = 1,
};
REGISTER_SOURCE(carrier_lookup_def)

static const source_def phone_reputation_def = {
  .id = "PHONE_REPUTATION", .collector = "osint_" "investigation",
  .name = "Phone Reputation", .run = run_reputation,
  .category = "investigation", .type = "api", .url = "http://apilayer.net/",
  .description = "Phone validity + line-type risk signal (VoIP/invalid).",
  .free_tier = 1,
};
REGISTER_SOURCE(phone_reputation_def)
