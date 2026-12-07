/* tests/unit/test_crypto_tracker.c — CRYPTO_TRACKER stores a balance only when
 * the explorer returned one.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). A
 * blockchain.info answer without `final_balance` (an error object such as
 * {"error":"not-found-or-invalid-arg",…}) produced "bitcoin balance
 * 0.00000000 BTC" — the zero-from-nothing OSINTsaas's audit names (§0c).
 * Pinned:
 *   1. an answer without final_balance emits NOTHING;
 *   2. a real answer emits the balance and one record per transaction;
 *   3. BlockCypher without `balance` emits nothing; with it, a record. */
#include "../../collectors/sources/crypto_tracker.c"
#include <assert.h>

static int g_fail;
static void ok(int c, const char *what) {
  printf("%s %s\n", c ? "  ok   " : "FAIL   ", what);
  if (!c) g_fail++;
}
static int g_n; static char g_title[256];
static int cap_emit(intel_sink *s, const intel_item *it) {
  (void)s; g_n++;
  if (it->title && !g_title[0]) snprintf(g_title, sizeof g_title, "%s", it->title);
  return 1;
}

int main(void) {
  printf("test_crypto_tracker\n");
  intel_sink sink = { NULL, cap_emit };
  const char *A = "1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa";

  cJSON *err = cJSON_Parse("{\"error\":\"not-found-or-invalid-arg\","
                           "\"message\":\"Item not found or argument invalid\"}");
  long avail = -1; int read = 0;
  g_n = 0;
  ok(btc_from_rawaddr(&sink, "bitcoin", A, err, &avail, &read) == 0 && g_n == 0,
     "an error object is not a zero balance: nothing emitted");
  cJSON_Delete(err);

  cJSON *good = cJSON_Parse("{\"address\":\"1A1z\",\"n_tx\":67759,\"final_balance\":10777084505,"
                            "\"txs\":[{\"hash\":\"aa\",\"result\":5000000000,\"time\":1231006505},"
                            "{\"hash\":\"bb\",\"result\":1,\"time\":1231006506}]}");
  g_n = 0; g_title[0] = 0;
  int e = btc_from_rawaddr(&sink, "bitcoin", A, good, &avail, &read);
  ok(e == 3 && g_n == 3, "a real answer: the balance and one record per transaction");
  ok(strstr(g_title, "107.77084505 BTC") != NULL, "…and the balance is the explorer's");
  ok(avail == 67759 && read == 2, "…and it knows how many transactions it did not read");
  cJSON_Delete(good);

  cJSON *bc0 = cJSON_Parse("{\"error\":\"Limits reached.\"}");
  g_n = 0;
  ok(from_blockcypher(&sink, "ethereum", "0xab", bc0, 1e18, "balance_eth", "ETH") == 0 && g_n == 0,
     "BlockCypher without balance: nothing");
  cJSON_Delete(bc0);
  cJSON *bc1 = cJSON_Parse("{\"balance\":5836636564042253784,\"n_tx\":130664}");
  g_n = 0; g_title[0] = 0;
  ok(from_blockcypher(&sink, "ethereum", "0xab", bc1, 1e18, "balance_eth", "ETH") == 1 &&
     strstr(g_title, "5.83") != NULL, "BlockCypher ETH balance in wei becomes ETH");
  cJSON_Delete(bc1);

  printf("test_crypto_tracker: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
