/* tests/unit/test_vessel_tracker.c — an identifier check is not a vessel.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). VESSEL_TRACKER
 * makes no request (OSINTsaas AUDIT.md §3.3 names the original for that) and
 * stored `success: true` for an IMO whose check digit is right. Owner's
 * decision 2026-12-12: collectors do not declare their own outcome, so the
 * check is no longer a finding with a "not_obtained" label on it. Pinned: a
 * valid IMO stores NO finding record; the local check is one status notice
 * that says it was computed locally and carries no self-declared outcome. */
#include "../../collectors/sources/vessel_tracker.c"
#include "_port_audit_helpers.h"

static char g_props[2048];
static int g_rec, g_notice;
static int cap(intel_sink *s, const intel_item *it) {
  (void)s;
  if (intel_item_is_notice(it)) {
    g_notice++;
    snprintf(g_props, sizeof g_props, "%s", it->properties_json ? it->properties_json : "");
  } else g_rec++;
  return 1;
}

int main(void) {
  printf("test_vessel_tracker\n");
  intel_sink sink = { NULL, cap };
  source_ctx ctx = {0};
  ctx.entity = "9074729";
  pa_ok(run(&ctx, &sink) == 0, "a valid IMO runs");
  pa_ok(g_rec == 0, "it stores no finding record");
  pa_ok(g_notice == 1 && strstr(g_props, "\"status\":\"computed_locally\"") != NULL,
        "the check is one status notice saying it was computed locally");
  pa_ok(strstr(g_props, "jo_outcome") == NULL && strstr(g_props, "\"success\":true") == NULL,
        "...with no self-declared outcome and no success claim");
  g_rec = g_notice = 0;
  ctx.entity = "Ever Given";
  pa_ok(run(&ctx, &sink) == 0 && g_rec == 0 && g_notice == 0, "a vessel name emits nothing");
  printf("test_vessel_tracker: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
