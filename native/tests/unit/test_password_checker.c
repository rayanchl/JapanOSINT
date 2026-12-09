/* tests/unit/test_password_checker.c — a breach check that did not happen is
 * not "Password appears secure".
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). With the Pwned
 * Passwords range request failing, the port's verdict fell through to the
 * local strength score and could read "GOOD — Password appears secure".
 * Pinned, offline (every proxy at a closed port): the run is -1 and the record
 * says NOT_SCREENED and jo_outcome not_obtained, never GOOD. */
#include "../../collectors/sources/password_checker.c"
#include "_port_audit_helpers.h"

static char g_body[8192], g_props[1024];
static int cap(intel_sink *s, const intel_item *it) {
  (void)s;
  snprintf(g_body, sizeof g_body, "%s", it->body ? it->body : "");
  snprintf(g_props, sizeof g_props, "%s", it->properties_json ? it->properties_json : "");
  return 1;
}

int main(void) {
  printf("test_password_checker\n");
  pa_unreachable();
  http_client *h = http_client_new();
  intel_sink sink = { NULL, cap };
  source_ctx ctx = {0};
  ctx.http = h; ctx.entity = "Tr0ub4dor&3-correct-horse-battery";
  int rc = run(&ctx, &sink);
  pa_ok(rc == -1, "breach corpus unreachable: -1");
  pa_ok(strstr(g_body, "NOT_SCREENED") && !strstr(g_body, "\"GOOD\""), "…NOT_SCREENED, never GOOD");
  pa_ok(strstr(g_props, "\"jo_outcome\":\"not_obtained\"") != NULL, "…and declares not_obtained");
  http_client_free(h);
  printf("test_password_checker: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
