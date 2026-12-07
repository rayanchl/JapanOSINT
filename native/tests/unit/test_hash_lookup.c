/* tests/unit/test_hash_lookup.c — HASH_LOOKUP says which source it could not
 * ask, and a lookup that reached nothing is not "unknown hash".
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). Both halves of
 * the port reached nothing (VirusTotal without its header, MalwareBazaar
 * without the Auth-Key abuse.ch requires) and returned 0. Pinned:
 *   1. no keys: one needs-credential notice per source, no record, no request;
 *   2. keys set, both unreachable: -1;
 *   3. not a hash: not looked up. */
#include "../../collectors/sources/hash_lookup.c"
#include "_port_audit_helpers.h"
#include <assert.h>

int main(void) {
  printf("test_hash_lookup\n");
  unsetenv("VIRUSTOTAL_API_KEY"); unsetenv("ABUSECH_AUTH_KEY"); unsetenv("MALWAREBAZAAR_AUTH_KEY"); unsetenv("ABUSE_CH_AUTH_KEY");
  http_client *h = http_client_new();
  pa_cap c = {0};
  intel_sink sink = { &c, pa_emit };
  source_ctx ctx = {0};
  ctx.http = h; ctx.entity = "44d88612fea8a8f36de82e1278abb02f"; ctx.source_id = "HASH_LOOKUP";
  int rc = run(&ctx, &sink);
  pa_ok(rc == 0 && c.records == 0 && c.cred == 2, "no keys: two needs-credential notices, no record");
  pa_ok(http_client_host_count(h) == 0, "no keys: no request");
  memset(&c, 0, sizeof c);
  ctx.entity = "Toyota";
  pa_ok(run(&ctx, &sink) == 0 && c.records + c.notices == 0, "not a hash: not looked up");
  http_client_free(h);

  setenv("VIRUSTOTAL_API_KEY", "unit-test-not-a-key", 1);
  setenv("ABUSECH_AUTH_KEY", "unit-test-not-a-key", 1);
  pa_unreachable();
  h = http_client_new();
  memset(&c, 0, sizeof c);
  ctx.http = h; ctx.entity = "44d88612fea8a8f36de82e1278abb02f";
  rc = run(&ctx, &sink);
  pa_ok(rc == -1 && c.records == 0, "both unreachable: -1, not an unknown hash");
  http_client_free(h);
  printf("test_hash_lookup: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
