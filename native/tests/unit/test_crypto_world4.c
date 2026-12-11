/* tests/unit/test_crypto_world4.c — the six non-Ethereum EVM balance rows
 * (BSCSCAN_BALANCE … GNOSIS_BALANCE) on Etherscan API V2.
 *
 * 2026-12-09. They called each explorer's own V1 host with a per-chain key.
 * Measured that day: BscScan/PolygonScan 301 to the migration page;
 * Arbiscan, Optimistic Etherscan and BaseScan HTTP 200 with the V1
 * deprecation notice (status "0"); GnosisScan's API host gone. The old parser
 * returned 0 — "looked, nothing there" — on that notice. Pinned, with bodies
 * recorded from api.etherscan.io and the retired hosts that day:
 *   1. the V1 deprecation notice, "Invalid API Key", the paid-plan refusal and
 *      a status "1" with a non-numeric result are NOT a balance: -1, no record
 *      (never a 0 balance);
 *   2. status "1" with a wei string is one record carrying that wei;
 *   3. each row asks api.etherscan.io/v2/api with its own chainid;
 *   4. no ETHERSCAN_API_KEY: a needs-credential notice and no record (no
 *      network is reachable here, so a request would have been -1). */
#include "../../collectors/sources/crypto_world4.c"
#include "_port_audit_helpers.h"

static const char DEPRECATED[] =
  "{\"status\":\"0\",\"message\":\"NOTOK\",\"result\":\"You are using a deprecated V1 "
  "endpoint, switch to Etherscan API V2 using https://docs.etherscan.io/v2-migration\"}";
static const char BADKEY[] =
  "{\"status\":\"0\",\"message\":\"NOTOK\",\"result\":\"Invalid API Key (#err2)\"}";
static const char PAID[] =
  "{\"status\":\"0\",\"message\":\"NOTOK\",\"result\":\"Free API access is not supported "
  "for this chain. Please upgrade your api plan for full chain coverage. "
  "https://etherscan.io/apis\"}";
static const char ODD[] = "{\"status\":\"1\",\"message\":\"OK\",\"result\":\"0 (pending)\"}";
static const char GOOD[] =
  "{\"status\":\"1\",\"message\":\"OK\",\"result\":\"40891631566070000000000\"}";

typedef struct { int records; char wei[64]; } bal_cap;
static int bal_emit(intel_sink *s, const intel_item *it) {
  bal_cap *c = (bal_cap *)s->ctx;
  if (intel_item_is_notice(it)) return 1;
  c->records++;
  cJSON *b = cJSON_Parse(it->body ? it->body : "{}");
  const char *w = jo_sv(b, "balance_wei");
  snprintf(c->wei, sizeof c->wei, "%s", w ? w : "");
  cJSON_Delete(b);
  return 1;
}

static int answer(const char *body, bal_cap *c) {
  memset(c, 0, sizeof *c);
  intel_sink sink = { c, bal_emit };
  source_ctx ctx = {0};
  ctx.entity = "0xde0B295669a9FD93d5F28D9Ec85E40f4cb697BAe";
  return evm_balance_answer(&ctx, &sink, "ARBISCAN_BALANCE", 42161, "arbitrum", "ETH",
                            "arbiscan.io", body);
}

int main(void) {
  printf("test_crypto_world4\n");
  bal_cap c;
  pa_ok(answer(DEPRECATED, &c) == -1 && c.records == 0, "V1 deprecation notice: -1, no 0 balance");
  pa_ok(answer(BADKEY, &c) == -1 && c.records == 0, "invalid key: -1, no record");
  pa_ok(answer(PAID, &c) == -1 && c.records == 0, "paid-plan refusal: -1, no record");
  pa_ok(answer(ODD, &c) == -1 && c.records == 0, "status 1 with a non-numeric result: -1");
  pa_ok(answer("<html>301 Moved Permanently</html>", &c) == -1 && c.records == 0,
        "a redirect page is not a balance");
  pa_ok(answer(GOOD, &c) == 1 && c.records == 1 && !strcmp(c.wei, "40891631566070000000000"),
        "a V2 wei answer is one record with that wei");

  char url[640];
  evm_balance_url(url, sizeof url, 137, "0xabc", "K");
  pa_ok(!strncmp(url, "https://api.etherscan.io/v2/api?chainid=137&module=account&action=balance",
                 strlen("https://api.etherscan.io/v2/api?chainid=137&module=account&action=balance")),
        "V2 URL with the chain's id");

  /* 4: every row, no key */
  pa_unreachable();
  unsetenv("ETHERSCAN_API_KEY");
  static const char *const ROWS[] = { "BSCSCAN_BALANCE", "POLYGONSCAN_BALANCE",
    "ARBISCAN_BALANCE", "OPTIMISM_BALANCE", "BASE_BALANCE", "GNOSIS_BALANCE", NULL };
  http_client *h = http_client_new();
  for (int i = 0; ROWS[i]; i++) {
    pa_cap cap = {0};
    intel_sink sink = { &cap, pa_emit };
    source_ctx ctx = {0};
    ctx.http = h; ctx.source_id = ROWS[i];
    ctx.entity = "0xde0B295669a9FD93d5F28D9Ec85E40f4cb697BAe";
    char what[160];
    snprintf(what, sizeof what, "%s without ETHERSCAN_API_KEY: needs-credential, no record", ROWS[i]);
    int rc = run(&ctx, &sink);
    pa_ok(rc == 0 && cap.records == 0 && cap.cred == 1, what);
  }
  http_client_free(h);
  printf("test_crypto_world4: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
