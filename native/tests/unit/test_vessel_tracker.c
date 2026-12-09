/* tests/unit/test_vessel_tracker.c — an identifier check is not a vessel.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). VESSEL_TRACKER
 * makes no request (OSINTsaas AUDIT.md §3.3 names the original for that) and
 * stored `success: true` for an IMO whose check digit is right. Pinned: the
 * record declares jo_outcome "not_obtained" (core/result_judge.h's contract)
 * and says it was computed locally, and claims no success. */
#include "../../collectors/sources/vessel_tracker.c"
#include "_port_audit_helpers.h"

static char g_props[2048], g_body[2048];
static int cap(intel_sink *s, const intel_item *it) {
  (void)s;
  snprintf(g_props, sizeof g_props, "%s", it->properties_json ? it->properties_json : "");
  snprintf(g_body, sizeof g_body, "%s", it->body ? it->body : "");
  return 1;
}

int main(void) {
  printf("test_vessel_tracker\n");
  intel_sink sink = { NULL, cap };
  source_ctx ctx = {0};
  ctx.entity = "9074729";
  pa_ok(run(&ctx, &sink) == 0, "a valid IMO runs");
  pa_ok(strstr(g_props, "\"jo_outcome\":\"not_obtained\"") != NULL, "it declares not_obtained");
  pa_ok(strstr(g_props, "computed_locally") != NULL, "…and says the check was local");
  pa_ok(strstr(g_props, "\"success\":true") == NULL && strstr(g_body, "\"success\":true") == NULL,
        "…and claims no success");
  printf("test_vessel_tracker: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
