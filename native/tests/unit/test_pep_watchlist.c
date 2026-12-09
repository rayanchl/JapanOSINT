/* tests/unit/test_pep_watchlist.c — an OpenSanctions screen that reached no
 * list never reads as a screen that found nothing.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). SANCTIONS_CHECK
 * (the OSINTsaas port) and OPENSANCTIONS called api.opensanctions.org without
 * a key, which it refuses, and every copy of the reading returned 0 on a
 * failed fetch: `error=no_data`, i.e. "no match", for a list never reached —
 * the CLEAR-without-a-list defect of OSINTsaas AUDIT.md §0g. All four ids now
 * run jo_opensanctions_search(). Pinned:
 *   1. no OPENSANCTIONS_API_KEY: one needs-credential notice per service, no
 *      record, no request;
 *   2. a key set but the list unreachable: -1 (not obtained), no record —
 *      the old copies returned 0 here;
 *   3. the declared total is read in both shapes the API has used. */
#include "../../collectors/sources/pep_watchlist.c"
#include "core/intel.h"
#include <assert.h>

static int g_fail;
static void ok(int c, const char *what) {
  printf("%s %s\n", c ? "  ok   " : "FAIL   ", what);
  if (!c) g_fail++;
}
typedef struct { int records, notices; char status[64]; } cap;
static int cap_emit(intel_sink *s, const intel_item *it) {
  cap *c = (cap *)s->ctx;
  if (intel_item_is_notice(it)) {
    c->notices++;
    cJSON *p = cJSON_Parse(it->properties_json ? it->properties_json : "{}");
    const char *st = jo_sv(p, "status");
    snprintf(c->status, sizeof c->status, "%s", st ? st : "");
    cJSON_Delete(p);
  } else c->records++;
  return 1;
}

int main(void) {
  printf("test_pep_watchlist\n");
  static const char *const svc[] = { "SANCTIONS_CHECK", "WATCHLIST_CHECK_NEW",
                                     "OPENSANCTIONS", "PEP_CHECK", NULL };
  unsetenv("OPENSANCTIONS_API_KEY");
  http_client *h = http_client_new();
  for (int i = 0; svc[i]; i++) {
    source_ctx ctx = {0};
    ctx.http = h; ctx.entity = "Vladimir Putin"; ctx.source_id = svc[i];
    cap c = {0};
    intel_sink sink = { &c, cap_emit };
    int rc = jo_opensanctions_search(&ctx, &sink, svc[i], NULL);
    char what[160];
    snprintf(what, sizeof what, "%s without a key: one needs-credential notice, no record", svc[i]);
    ok(rc == 0 && c.records == 0 && c.notices == 1 && !strcmp(c.status, "needs_credential"), what);
  }
  ok(http_client_host_count(h) == 0, "…and no request was made");
  http_client_free(h);

  /* 2. A key, and a list that cannot be reached: every proxy variable points
   * at a closed local port, so this is a transport failure, offline. */
  setenv("OPENSANCTIONS_API_KEY", "unit-test-not-a-key", 1);
  static const char *const px[] = { "https_proxy", "HTTPS_PROXY", "http_proxy",
                                    "HTTP_PROXY", "ALL_PROXY", "all_proxy", NULL };
  for (int i = 0; px[i]; i++) setenv(px[i], "http://127.0.0.1:9", 1);
  unsetenv("no_proxy"); unsetenv("NO_PROXY");
  h = http_client_new();
  source_ctx ctx = {0};
  ctx.http = h; ctx.entity = "Vladimir Putin"; ctx.source_id = "SANCTIONS_CHECK";
  cap c = {0};
  intel_sink sink = { &c, cap_emit };
  int rc = jo_opensanctions_search(&ctx, &sink, "SANCTIONS_CHECK", NULL);
  ok(rc == -1 && c.records == 0, "list not reached: -1, never an empty screen");
  http_client_free(h);
  unsetenv("OPENSANCTIONS_API_KEY");

  cJSON *a = cJSON_Parse("{\"total\":{\"value\":37,\"relation\":\"eq\"},\"results\":[]}");
  cJSON *b = cJSON_Parse("{\"total\":12,\"results\":[]}");
  cJSON *n = cJSON_Parse("{\"results\":[]}");
  ok(os_total(a) == 37 && os_total(b) == 12 && os_total(n) == -1, "the declared total, both shapes");
  cJSON_Delete(a); cJSON_Delete(b); cJSON_Delete(n);

  printf("test_pep_watchlist: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
