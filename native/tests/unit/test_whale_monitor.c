/* tests/unit/test_whale_monitor.c — WHALE_ALERT answers about an address or
 * not at all.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). For a query
 * that was not an address ("Toyota") the port stored the entire DeFiLlama
 * protocol list and Bitcoin's network statistics — 9,197 records attributed
 * to the query, none about it (rule 4d). OSINTsaas removed the module
 * (its AUDIT.md §0c). The row is now a fold of CRYPTO_TRACKER and
 * EXCHANGE_FLOW. Pinned:
 *   1. a name, a word, a hash, an IP: no request at all, nothing emitted;
 *   2. the address shapes CRYPTO_TRACKER reads are recognised. */
#include "../../collectors/sources/whale_monitor.c"
#include "core/httpclient.h"
#include <assert.h>
#include <stdio.h>

static int g_fail;
static void ok(int c, const char *what) {
  printf("%s %s\n", c ? "  ok   " : "FAIL   ", what);
  if (!c) g_fail++;
}
static int g_n;
static int cap_emit(intel_sink *s, const intel_item *it) { (void)s; (void)it; g_n++; return 1; }

int main(void) {
  printf("test_whale_monitor\n");
  http_client *h = http_client_new();
  intel_sink sink = { NULL, cap_emit };
  static const char *const not_addr[] = { "Toyota", "bitcoin whales", "8.8.8.8",
    "44d88612fea8a8f36de82e1278abb02f", "John Smith", NULL };
  for (int i = 0; not_addr[i]; i++) {
    source_ctx ctx = {0};
    ctx.http = h; ctx.entity = not_addr[i]; ctx.source_id = "WHALE_ALERT";
    g_n = 0;
    int rc = run(&ctx, &sink);
    char what[160];
    snprintf(what, sizeof what, "'%s': not an address, nothing emitted", not_addr[i]);
    ok(rc == 0 && g_n == 0, what);
  }
  ok(http_client_host_count(h) == 0, "…and no request was made for any of them");
  http_client_free(h);

  ok(looks_like_address("0xd8dA6BF26964aF9D7eEd9e03E53415D37aA96045"), "an Ethereum address");
  ok(looks_like_address("1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa"), "a P2PKH Bitcoin address");
  ok(looks_like_address("bc1qgdjqv0av3q56jvd82tkdjpy7gdp9ut8tlqmgrpmv24sq90ecnvqqjwvw97"),
     "a bech32 Bitcoin address");
  ok(!looks_like_address("0xd8dA6BF2"), "a short hex string is not one");

  printf("test_whale_monitor: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
