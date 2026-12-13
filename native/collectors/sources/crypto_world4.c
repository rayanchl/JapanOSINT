/* collectors/sources/crypto_world4.c
 * OSINT services — EVM address balances through Etherscan API V2. Pivot on
 * ctx->entity (an 0x address).
 *
 *   ETHERSCAN_BALANCE   chainid 1      (ETH)   → crypto_onchain.c (DEFI_TRACKER)
 *   BSCSCAN_BALANCE     chainid 56     (BNB)   paid Etherscan plan
 *   POLYGONSCAN_BALANCE chainid 137    (POL/MATIC)
 *   ARBISCAN_BALANCE    chainid 42161  (ETH)
 *   OPTIMISM_BALANCE    chainid 10     (ETH)   paid Etherscan plan
 *   BASE_BALANCE        chainid 8453   (ETH)   paid Etherscan plan
 *   GNOSIS_BALANCE      chainid 100    (xDAI)  paid Etherscan plan
 *
 * 2026-12-09. These six called each explorer's own V1 host
 * (api.bscscan.com/api, api.polygonscan.com/api, api.arbiscan.io/api,
 * api-optimistic.etherscan.io/api, api.basescan.org/api, api.gnosisscan.io/api)
 * with a per-chain key. Measured that day: BscScan and PolygonScan answer
 * 301 to docs.etherscan.io/v2-migration; Arbiscan, Optimistic Etherscan and
 * BaseScan answer HTTP 200 {"status":"0","message":"NOTOK","result":"You are
 * using a deprecated V1 endpoint…"}; GnosisScan's API host no longer
 * answers. And the old parser returned 0 ("looked, nothing there") on that
 * notice. Etherscan's migration guide: every V1 call works at
 * api.etherscan.io/v2/api with a `chainid` and ONE Etherscan key, "instead
 * of the old explorer key". So all six read ETHERSCAN_API_KEY now (unset:
 * a needs-credential notice and no request), and a balance is stored only
 * when status is "1" and result is a decimal wei string (the same
 * jo_etherscan_wei_ok() crypto_onchain.c uses). Anything else — the V1
 * notice, "Invalid API Key", "Free API access is not supported for this
 * chain" (BSC, OP, Base and Gnosis need a paid plan, per
 * api.etherscan.io/v2/chainlist) — is not obtained (-1), never a 0 balance.
 * Pinned by tests/unit/test_crypto_world4.c with recorded bodies. */
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "_jp_osint.inc"
#include "_credential_notice.inc"  /* key gates file a needs-credential notice */

/* crypto_onchain.c — the one Etherscan (Ethereum mainnet) balance reading. */
int jo_eth_balance_run(const source_ctx *ctx, intel_sink *sink);


int jo_etherscan_wei_ok(const cJSON *j, const char **wei);

/* The V2 balance URL for a chain. Returns snprintf's length. */
static int evm_balance_url(char *url, size_t cap, int chainid, const char *enc,
                           const char *key) {
  return snprintf(url, cap,
    "https://api.etherscan.io/v2/api?chainid=%d&module=account&action=balance&address=%s&tag=latest&apikey=%s",
    chainid, enc, key);
}

static int evm_balance_answer(const source_ctx *ctx, intel_sink *sink,
                              const char *service, int chainid, const char *chain,
                              const char *symbol, const char *explorer, const char *body);

static int etherscan_family(const source_ctx *ctx, intel_sink *sink,
                            const char *service, int chainid,
                            const char *chain, const char *symbol, const char *explorer,
                            const char *enc) {
  const char *key = jo_env("ETHERSCAN_API_KEY");
  if (!key) return jo_needs_credential(sink, service, "Etherscan API V2 (address balance)",
                                       (const char *const[]){"ETHERSCAN_API_KEY", NULL},
                                       NULL,
                                       "Etherscan API V2: one Etherscan key serves every chain; some chains need a paid plan");
  char url[640];
  evm_balance_url(url, sizeof url, chainid, enc, key);
  const char *hdrs[] = { "Accept: application/json", NULL };
  char *body = jo_get(ctx, url, hdrs, service);
  if (!body) return jo_fail_rc(jo_last_status(), 0);
  int rc = evm_balance_answer(ctx, sink, service, chainid, chain, symbol, explorer, body);
  free(body);
  return rc;
}

/* One V2 balance answer (the raw body) → one record, or -1 when the answer
 * is not a balance. Separate from the fetch so the recorded bodies in
 * tests/unit/test_crypto_world4.c go through exactly this. */
static int evm_balance_answer(const source_ctx *ctx, intel_sink *sink,
                              const char *service, int chainid, const char *chain,
                              const char *symbol, const char *explorer, const char *body) {
  cJSON *root = cJSON_Parse(body);
  if (!root) return -1;
  const char *result = NULL;
  if (!jo_etherscan_wei_ok(root, &result)) {
    /* An answer that is not a balance is not a balance of zero. */
    fprintf(stderr, "[%s] Etherscan V2 chainid=%d answered status=%s message=%s — no balance stored\n",
            service, chainid, jo_sv(root, "status") ? jo_sv(root, "status") : "?",
            jo_sv(root, "message") ? jo_sv(root, "message") : "?");
    cJSON_Delete(root);
    return -1;
  }
  /* wei → coin via long double to avoid overflow on big balances */
  long double wei = strtold(result, NULL);
  double coin = (double)(wei / 1e18L);
  cJSON *d = cJSON_CreateObject();
  cJSON_AddStringToObject(d, "address", ctx->entity);
  cJSON_AddStringToObject(d, "chain", chain);
  cJSON_AddStringToObject(d, "balance_wei", result);
  cJSON_AddNumberToObject(d, "balance", coin);
  cJSON_AddStringToObject(d, "symbol", symbol);
  cJSON_AddStringToObject(d, "source", service);
  cJSON_AddNumberToObject(d, "chainid", chainid);
  char *bj = cJSON_PrintUnformatted(d); cJSON_Delete(d);
  cJSON *p = cJSON_CreateObject();
  cJSON_AddStringToObject(p, "service", service);
  cJSON_AddStringToObject(p, "chain", chain);
  cJSON_AddStringToObject(p, "address", ctx->entity);
  cJSON_AddBoolToObject(p, "success", 1);
  jo_props_absorb(p, bj); char *pj = cJSON_PrintUnformatted(p); cJSON_Delete(p);
  char tags[96]; snprintf(tags, sizeof tags, "[\"osint-search\",\"%s\"]", service);
  char rk[300], link[360], title[320];
  snprintf(rk, sizeof rk, "%s:%s", chain, ctx->entity);
  snprintf(link, sizeof link, "https://%s/address/%s", explorer, ctx->entity);
  snprintf(title, sizeof title, "%s %s (%.6f %s)", chain, ctx->entity, coin, symbol);
  intel_item it = {0};
  it.remote_key = rk; it.title = title; it.summary = symbol;
  it.body = bj; it.link = link; it.lang = "en";
  it.record_type = "crypto-address";
  it.properties_json = pj; it.tags_json = tags;
  int rc = sink->emit(sink, &it);
  free(bj); free(pj);
  cJSON_Delete(root);
  return rc >= 0 ? 1 : 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *q = ctx->entity;
  if (!q || !*q) return 0;
  const char *sid = ctx->source_id ? ctx->source_id : "";
  char *enc = jo_urlencode(q);
  if (!enc) return 0;
  int n = 0;
  /* ETHERSCAN_BALANCE is the same reading as DEFI_TRACKER and is now that
   * implementation (crypto_onchain.c, Etherscan V2): this row's V1 call
   * answers every address with the deprecation notice, status "0", so it had
   * stored nothing since V1 was switched off (audit 2026-12-07). The other
   * explorers keep their own hosts here. */
  if      (!strcmp(sid, "ETHERSCAN_BALANCE"))   { free(enc); return jo_eth_balance_run(ctx, sink); }
  else if (!strcmp(sid, "BSCSCAN_BALANCE"))     n = etherscan_family(ctx, sink, "BSCSCAN_BALANCE", 56, "bsc", "BNB", "bscscan.com", enc);
  else if (!strcmp(sid, "POLYGONSCAN_BALANCE")) n = etherscan_family(ctx, sink, "POLYGONSCAN_BALANCE", 137, "polygon", "POL", "polygonscan.com", enc);
  else if (!strcmp(sid, "ARBISCAN_BALANCE"))    n = etherscan_family(ctx, sink, "ARBISCAN_BALANCE", 42161, "arbitrum", "ETH", "arbiscan.io", enc);
  else if (!strcmp(sid, "OPTIMISM_BALANCE"))    n = etherscan_family(ctx, sink, "OPTIMISM_BALANCE", 10, "optimism", "ETH", "optimistic.etherscan.io", enc);
  else if (!strcmp(sid, "BASE_BALANCE"))        n = etherscan_family(ctx, sink, "BASE_BALANCE", 8453, "base", "ETH", "basescan.org", enc);
  else if (!strcmp(sid, "GNOSIS_BALANCE"))      n = etherscan_family(ctx, sink, "GNOSIS_BALANCE", 100, "gnosis", "xDAI", "gnosisscan.io", enc);
  free(enc);
  fprintf(stderr, "[%s] emitted %d\n", sid, n);
  return n < 0 ? -1 : 0;
}

#define C4_DEF(sym, ID, NM, DESC) \
  static const source_def sym = { .id = ID, .collector = "osint_" "cyber", .name = NM, \
    .name_ja = NM, .update_interval_sec = 0, .run = run, .category = "cyber", \
    .type = "api", .url = "internal://osint/crypto", .description = DESC, \
    .layer = NULL, .free_tier = 0 }; \
  REGISTER_SOURCE(sym)

C4_DEF(c4_eth_def, "ETHERSCAN_BALANCE", "Etherscan ETH Balance",
  "Etherscan (ETHERSCAN_API_KEY): Ethereum address balance.");
C4_DEF(c4_bsc_def, "BSCSCAN_BALANCE", "BscScan BNB Balance",
  "Etherscan API V2, chainid 56 (ETHERSCAN_API_KEY; paid plan): BNB Chain address balance.");
C4_DEF(c4_poly_def, "POLYGONSCAN_BALANCE", "PolygonScan MATIC Balance",
  "Etherscan API V2, chainid 137 (ETHERSCAN_API_KEY): Polygon address balance.");
C4_DEF(c4_arb_def, "ARBISCAN_BALANCE", "Arbiscan Balance",
  "Etherscan API V2, chainid 42161 (ETHERSCAN_API_KEY): Arbitrum One address balance.");
C4_DEF(c4_op_def, "OPTIMISM_BALANCE", "Optimism Balance",
  "Etherscan API V2, chainid 10 (ETHERSCAN_API_KEY; paid plan): OP Mainnet address balance.");
C4_DEF(c4_base_def, "BASE_BALANCE", "BaseScan Balance",
  "Etherscan API V2, chainid 8453 (ETHERSCAN_API_KEY; paid plan): Base address balance.");
C4_DEF(c4_gnosis_def, "GNOSIS_BALANCE", "GnosisScan Balance",
  "Etherscan API V2, chainid 100 (ETHERSCAN_API_KEY; paid plan): Gnosis Chain address balance (xDAI).");
