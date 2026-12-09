/* tests/unit/test_company_lookup.c — one OpenCorporates search, keyed.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). COMPANY_LOOKUP
 * (the OSINTsaas port) called OpenCorporates without the token it requires and
 * returned 0 on the 401 — "no such company". It now runs
 * jo_opencorporates_search(). Pinned:
 *   1. no OPENCORPORATES_API_KEY: a needs-credential notice under the calling
 *      row, no record, no request;
 *   2. a key and an unreachable register: -1. */
#include "../../collectors/sources/company_lookup.c"
#include "_port_audit_helpers.h"
#include <assert.h>

int main(void) {
  printf("test_company_lookup\n");
  unsetenv("OPENCORPORATES_API_KEY");
  http_client *h = http_client_new();
  pa_cap c = {0};
  intel_sink sink = { &c, pa_emit };
  source_ctx ctx = {0};
  ctx.http = h; ctx.entity = "Toyota";
  int rc = run(&ctx, &sink);
  pa_ok(rc == 0 && c.records == 0 && c.cred == 1, "no key: a needs-credential notice, no record");
  pa_ok(http_client_host_count(h) == 0, "no key: no request");
  http_client_free(h);
  setenv("OPENCORPORATES_API_KEY", "unit-test-not-a-key", 1);
  pa_unreachable();
  h = http_client_new();
  memset(&c, 0, sizeof c);
  ctx.http = h;
  rc = run(&ctx, &sink);
  pa_ok(rc == -1 && c.records == 0, "register unreachable: -1, not 'no such company'");
  http_client_free(h);
  unsetenv("OPENCORPORATES_API_KEY");
  printf("test_company_lookup: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
