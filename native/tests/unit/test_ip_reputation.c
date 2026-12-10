/* tests/unit/test_ip_reputation.c — IP_REPUTATION says when it assessed
 * nothing.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). The OSINTsaas
 * port returned 0 and stored nothing with neither key set — "not assessed"
 * reading as "no reputation data" — and kept a copy of the two calls
 * ABUSEIPDB_CHECK / IPQUALITYSCORE_IP make. It now runs those. Pinned:
 *   1. no keys: a needs-credential notice, no record, no request;
 *   2. a private or non-IP value: not looked up. */
#include "../../collectors/sources/ip_reputation.c"
#include "core/intel.h"
#include "core/httpclient.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static int g_fail;
static void ok(int c, const char *what) {
  printf("%s %s\n", c ? "  ok   " : "FAIL   ", what);
  if (!c) g_fail++;
}
static int g_rec, g_not;
static int cap_emit(intel_sink *s, const intel_item *it) {
  (void)s;
  if (intel_item_is_notice(it)) g_not++; else g_rec++;
  return 1;
}

int main(void) {
  printf("test_ip_reputation\n");
  unsetenv("ABUSEIPDB_API_KEY"); unsetenv("IPQUALITYSCORE_KEY"); unsetenv("IPQS_API_KEY");
  http_client *h = http_client_new();
  intel_sink sink = { NULL, cap_emit };
  source_ctx ctx = {0};
  ctx.http = h; ctx.source_id = "IP_REPUTATION"; ctx.entity = "8.8.8.8";
  g_rec = g_not = 0;
  int rc = run(&ctx, &sink);
  ok(rc == 0 && g_rec == 0 && g_not >= 1, "no keys: a needs-credential notice, no record");
  ok(http_client_host_count(h) == 0, "no keys: no request");
  static const char *const skip[] = { "10.1.2.3", "192.168.0.1", "example.com", "Toyota", NULL };
  for (int i = 0; skip[i]; i++) {
    g_rec = g_not = 0;
    ctx.entity = skip[i];
    char what[96]; snprintf(what, sizeof what, "'%s' is not looked up", skip[i]);
    ok(run(&ctx, &sink) == 0 && g_rec + g_not == 0, what);
  }
  http_client_free(h);
  printf("test_ip_reputation: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
