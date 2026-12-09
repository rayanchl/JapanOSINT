/* tests/unit/test_geocoding_refused.c — a refused upstream is not "nothing found".
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv): GEOCODING, ADDRESS_RESOLVER and REVERSE_GEOCODING (one implementation since the fold)
 * returned 0 when the upstream refused or did not answer, which the
 * dispatcher reports as error=no_data — "looked, nothing there" for a lookup
 * that reached nothing. Pinned: with every proxy variable pointing at a closed
 * local port (a transport failure, offline), the run returns -1 and emits no
 * record. */
#include "../../collectors/sources/geocoding.c"
#include <assert.h>

static int g_n;
static int cap_emit(intel_sink *s, const intel_item *it) { (void)s; (void)it; g_n++; return 1; }

int main(void) {
  printf("test_geocoding_refused\n");
  static const char *const px[] = { "https_proxy", "HTTPS_PROXY", "http_proxy",
                                    "HTTP_PROXY", "ALL_PROXY", "all_proxy", NULL };
  for (int i = 0; px[i]; i++) setenv(px[i], "http://127.0.0.1:9", 1);
  unsetenv("no_proxy"); unsetenv("NO_PROXY"); unsetenv("NEWSAPI_KEY");
  http_client *h = http_client_new();
  intel_sink sink = { NULL, cap_emit };
  source_ctx ctx = {0};
  ctx.http = h; ctx.entity = "35.6586,139.7454";
  int rc = jo_geocode_svc(&ctx, &sink, "REVERSE_GEOCODING");
  http_client_free(h);
  int ok = rc == -1 && g_n == 0;
  printf("%s upstream unreachable: rc=%d records=%d (want -1, 0)\n", ok ? "  ok   " : "FAIL   ", rc, g_n);
  printf("test_geocoding_refused: %s\n", ok ? "ok" : "FAILED");
  return ok ? 0 : 1;
}
