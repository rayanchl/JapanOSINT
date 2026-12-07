/* tests/unit/test_phone_intel.c — a prefix table is not a phone lookup.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). Without
 * NumVerify the three phone pivots stored the input checked against an E.164
 * prefix/length table as a successful lookup, and the table had Japan's
 * national length as 10 only — so +81 3-1234-5678, a well-formed Tokyo
 * landline, was "valid: false" and PHONE_REPUTATION called it "risk: high
 * (invalid/unallocated number)". Pinned:
 *   1. a 9-digit Japanese national number passes the length check;
 *   2. without a NumVerify key: the record declares jo_outcome not_obtained,
 *      a needs-credential notice is filed, and no request is made;
 *   3. PHONE_REPUTATION states no risk from the local table. */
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

int main(void) {
  printf("test_phone_intel\n");
  cJSON *v = validate_phone("+81312345678");
  pa_ok(cJSON_IsTrue(cJSON_GetObjectItem(v, "valid")), "+81 3-1234-5678 passes the length check");
  cJSON_Delete(v);

  unsetenv("NUMVERIFY_API_KEY"); unsetenv("NUMVERIFY_KEY");
  http_client *h = http_client_new();
  intel_sink sink = { NULL, cap };
  source_ctx ctx = {0};
  ctx.http = h; ctx.entity = "+81312345678";
  g_rec = g_cred = 0;
  pa_ok(run_reputation(&ctx, &sink) == 0 && g_rec == 1 && g_cred == 1,
        "no key: one record and a needs-credential notice");
  pa_ok(strstr(g_body, "\"jo_outcome\":\"not_obtained\"") != NULL, "…the record declares not_obtained");
  pa_ok(strstr(g_body, "\"risk\":null") != NULL && !strstr(g_body, "risk\":\"high"),
        "…and states no risk from the local table");
  pa_ok(http_client_host_count(h) == 0, "…and no request was made");
  http_client_free(h);
  printf("test_phone_intel: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
