/* tests/unit/test_crypto_onchain.c — DEFI_TRACKER / EXCHANGE_FLOW never turn
 * an Etherscan refusal into a balance, and never call it without a key.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). The port
 * called Etherscan V1, which answers every address HTTP 200
 * {"status":"0","message":"NOTOK","result":"You are using a deprecated V1
 * endpoint…"}, and ran strtod() on `result` without reading `status` — the
 * defect OSINTsaas removed its whale monitor for (its AUDIT.md §0c): a record
 * saying `balance_eth: 0` for any address. Without a key it returned 0 and
 * said nothing. Pinned:
 *   1. the deprecation notice, a rate-limit text, an error status and a
 *      non-numeric result are NOT a balance; a digit string with status "1" is;
 *   2. txlist: "No transactions found" with [] is an answer, a text result is not;
 *   3. no ETHERSCAN_API_KEY: one needs-credential notice, no record, and no
 *      request (the http client saw no host);
 *   4. a value that is not an Ethereum address is not looked up. */
#include "../../collectors/sources/crypto_onchain.c"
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

static int wei(const char *json) {
  cJSON *j = cJSON_Parse(json);
  const char *w = NULL;
  int r = etherscan_wei_ok(j, &w);
  cJSON_Delete(j);
  return r;
}
static int txl(const char *json) {
  cJSON *j = cJSON_Parse(json);
  const cJSON *a = NULL;
  int r = etherscan_txlist_ok(j, &a);
  cJSON_Delete(j);
  return r;
}

int main(void) {
  printf("test_crypto_onchain\n");
  ok(!wei("{\"status\":\"0\",\"message\":\"NOTOK\",\"result\":\"You are using a "
          "deprecated V1 endpoint, switch to Etherscan API V2\"}"),
     "the V1 deprecation notice is not a balance");
  ok(!wei("{\"status\":\"0\",\"message\":\"NOTOK\",\"result\":\"Max rate limit reached\"}"),
     "a rate-limit sentence is not a balance");
  ok(!wei("{\"status\":\"1\",\"message\":\"OK\",\"result\":\"Invalid API Key\"}"),
     "status 1 with a text result is not a balance");
  ok(!wei("{\"status\":\"1\",\"message\":\"OK\",\"result\":\"\"}"), "an empty result is not 0");
  ok(wei("{\"status\":\"1\",\"message\":\"OK\",\"result\":\"5836636564042253784\"}"),
     "a wei digit string with status 1 is a balance");
  ok(wei("{\"status\":\"1\",\"message\":\"OK\",\"result\":\"0\"}"),
     "a real zero (status 1, \"0\") is still a balance");

  ok(txl("{\"status\":\"0\",\"message\":\"No transactions found\",\"result\":[]}"),
     "txlist: the documented empty answer is an answer");
  ok(!txl("{\"status\":\"0\",\"message\":\"NOTOK\",\"result\":\"Invalid API Key\"}"),
     "txlist: a refusal is not an empty list");
  ok(txl("{\"status\":\"1\",\"message\":\"OK\",\"result\":[{\"hash\":\"0x1\"}]}"),
     "txlist: status 1 with rows");

  unsetenv("ETHERSCAN_API_KEY");
  http_client *h = http_client_new();
  source_ctx ctx = {0};
  ctx.http = h;
  ctx.entity = "0xd8dA6BF26964aF9D7eEd9e03E53415D37aA96045";
  ctx.source_id = "DEFI_TRACKER";
  cap c = {0};
  intel_sink sink = { &c, cap_emit };
  int rc = defi_run(&ctx, &sink);
  ok(rc == 0 && c.records == 0 && c.notices == 1 && !strcmp(c.status, "needs_credential"),
     "no key: DEFI_TRACKER files one needs-credential notice and no record");
  memset(&c, 0, sizeof c);
  ctx.source_id = "EXCHANGE_FLOW";
  rc = flow_run(&ctx, &sink);
  ok(rc == 0 && c.records == 0 && c.notices == 1, "no key: EXCHANGE_FLOW the same");
  ok(http_client_host_count(h) == 0, "no key: no request was made");

  memset(&c, 0, sizeof c);
  ctx.entity = "Toyota";
  ok(defi_run(&ctx, &sink) == 0 && c.records + c.notices == 0,
     "not an address: not looked up, nothing said");
  http_client_free(h);

  printf("test_crypto_onchain: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
