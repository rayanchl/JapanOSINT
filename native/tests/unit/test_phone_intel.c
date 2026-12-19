/* tests/unit/test_phone_intel.c — the phone pivots report what NumVerify
 * stated, and nothing when it stated nothing.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv): without
 * NumVerify the three phone pivots stored the input checked against a local
 * E.164 prefix/length table as a lookup, and PHONE_REPUTATION derived "risk:
 * high (invalid/unallocated number)" from it for a well-formed Tokyo landline.
 * Owner's decision 2026-12-12: no local verdict and no self-declared outcome;
 * honesty by structure. Pinned, offline:
 *   1. no key: a needs-credential notice, NO record, no request;
 *   2. a key and an unreachable upstream: -1, no record;
 *   3. NumVerify's `success:false` envelope, an HTML page, and a JSON body
 *      with no `valid` are not answers;
 *   4. an answer is stored with NumVerify's own fields and no `risk`. */
#include "../../collectors/sources/phone_intel.c"
#include "_port_audit_helpers.h"

static char g_body[4096];
static int g_rec, g_cred;
static int cap(intel_sink *s, const intel_item *it) {
  (void)s;
  if (intel_item_is_notice(it)) { if (strstr(it->properties_json, "needs_credential")) g_cred++; }
  else { g_rec++; snprintf(g_body, sizeof g_body, "%s", it->body ? it->body : ""); }
  return 1;
}

static const char BADKEY[] =
  "{\"success\":false,\"error\":{\"code\":101,\"type\":\"invalid_access_key\","
  "\"info\":\"You have not supplied a valid API Access Key.\"}}";
static const char GOOD[] =
  "{\"valid\":true,\"number\":\"81312345678\",\"local_format\":\"0312345678\","
  "\"international_format\":\"+81312345678\",\"country_prefix\":\"+81\","
  "\"country_code\":\"JP\",\"country_name\":\"Japan\",\"location\":\"Tokyo\","
  "\"carrier\":\"\",\"line_type\":\"landline\"}";
static const char INVALID[] =
  "{\"valid\":false,\"number\":\"1234567\",\"local_format\":\"\","
  "\"international_format\":\"\",\"country_prefix\":\"\",\"country_code\":\"\","
  "\"country_name\":\"\",\"location\":\"\",\"carrier\":\"\",\"line_type\":null}";

int main(void) {
  printf("test_phone_intel\n");
  pa_unreachable();
  unsetenv("NUMVERIFY_API_KEY"); unsetenv("NUMVERIFY_KEY");
  http_client *h = http_client_new();
  intel_sink sink = { NULL, cap };
  source_ctx ctx = {0};
  ctx.http = h; ctx.entity = "+81312345678";
  g_rec = g_cred = 0;
  pa_ok(run_reputation(&ctx, &sink) == 0 && g_rec == 0 && g_cred == 1,
        "no key: a needs-credential notice and no record");
  pa_ok(http_client_host_count(h) == 0, "...and no request was made");

  setenv("NUMVERIFY_API_KEY", "unit-test-key", 1);
  g_rec = g_cred = 0;
  pa_ok(run_lookup(&ctx, &sink) == -1 && g_rec == 0 && g_cred == 0,
        "a key and an unreachable upstream: -1, no record");
  unsetenv("NUMVERIFY_API_KEY");
  http_client_free(h);

  pa_ok(numverify_answer(BADKEY) == NULL, "success:false is not an answer");
  pa_ok(numverify_answer("<html>Access denied</html>") == NULL, "an HTML page is not an answer");
  pa_ok(numverify_answer("{\"message\":\"rate limited\"}") == NULL,
        "JSON with no `valid` is not an answer");
  pa_ok(numverify_answer(NULL) == NULL, "no body is not an answer");

  cJSON *nv = numverify_answer(GOOD);
  pa_ok(nv != NULL, "a NumVerify answer parses");
  g_rec = 0;
  pa_ok(nv && phone_emit(&sink, "PHONE_REPUTATION", "[]", 2, "+81312345678", "+81312345678", nv) == 0 &&
        g_rec == 1, "...and is stored as one record");
  pa_ok(strstr(g_body, "\"valid\":true") && strstr(g_body, "\"line_type\":\"landline\"") &&
        strstr(g_body, "\"location\":\"Tokyo\""), "...with NumVerify's own fields");
  pa_ok(!strstr(g_body, "risk") && !strstr(g_body, "jo_outcome") && !strstr(g_body, "likely_type") &&
        !strstr(g_body, "computed_locally"), "...and no local verdict or self-declared outcome");

  nv = numverify_answer(INVALID);
  g_rec = 0;
  pa_ok(nv && phone_emit(&sink, "PHONE_REPUTATION", "[]", 2, "1234567", "1234567", nv) == 0 &&
        g_rec == 1 && strstr(g_body, "\"valid\":false") && !strstr(g_body, "high"),
        "NumVerify's own valid:false is stored as it stated it, with no risk word");
  printf("test_phone_intel: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
