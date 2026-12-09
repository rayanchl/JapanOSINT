/* collectors/osint/sources/crypto_tracker.c
 * OSINT service — faithful port of OSINTsaas osint_tools/crypto_tracker.c
 * (crypto_track_address ← handle_crypto_tracker). Canonical SERVICE id in
 * osint_dispatcher.c: {SERVICE_CRYPTO_TRACKER, handle_crypto_tracker,
 * "CRYPTO_TRACKER", true} (aliases BLOCKCHAIN_EXPLORER /
 * CRYPTO_EXCHANGE_MONITOR share the same handler; primary = CRYPTO_TRACKER).
 * Entity = a crypto address (BTC/ETH/LTC/DOGE/DASH/… auto-detected via
 * crypto_detect_type, reproduced verbatim). Keyless public APIs:
 * blockchain.info and api.blockcypher.com (Ethereum included — see run()).
 *
 * PER-RECORD EMIT: instead of one summary blob, this explodes the real fetched
 * data into distinct intel_items:
 *   - one item per CHAIN that returned real balance data for the address
 *       → remote_key "crypto:<chain>:<address>"
 *         title       "<chain> balance <amount>"
 *         body        real balance / tx_count / wei fields for that chain
 *   - one item per recent TRANSACTION (BTC rawaddr returns a tx list)
 *       → remote_key "tx:<hash>"
 * All values are real values fetched from blockchain.info / BlockCypher /
 * Etherscan; nothing is fabricated. Unknown/unresolved address (no balance
 * fetched) → NOTHING is emitted and run() returns 0. */
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "_timefmt.inc"
#include "lib/jocore.h"   /* jo_props_absorb */

typedef enum { C_UNKNOWN, C_BTC, C_ETH, C_LTC, C_DOGE, C_DASH,
               C_BCH, C_MONERO } ctype_t;

/* Verbatim port of crypto_detect_type. */
static ctype_t detect_type(const char *a) {
  if (!a || !*a) return C_UNKNOWN;
  size_t len = strlen(a);
  if ((a[0] == '1' || a[0] == '3') && (len >= 26 && len <= 35)) return C_BTC;
  if (!strncmp(a, "bc1", 3) && len >= 42) return C_BTC;
  if (!strncmp(a, "0x", 2) && len == 42) {
    for (size_t i = 2; i < len; i++)
      if (!isxdigit((unsigned char)a[i])) return C_UNKNOWN;
    return C_ETH;
  }
  if ((a[0] == 'L' || a[0] == 'M') && (len >= 26 && len <= 35)) return C_LTC;
  if (!strncmp(a, "ltc1", 4)) return C_LTC;
  if (a[0] == 'D' && (len >= 26 && len <= 35)) return C_DOGE;
  if ((a[0] == 'q' || a[0] == 'p') && len == 42) return C_BCH;
  if (a[0] == 'X' && (len >= 26 && len <= 35)) return C_DASH;
  if ((a[0] == '4' || a[0] == '8') && (len >= 95 && len <= 106)) return C_MONERO;
  return C_UNKNOWN;
}

static const char *type_str(ctype_t t) {
  switch (t) {
    case C_BTC: return "bitcoin";
    case C_ETH: return "ethereum";
    case C_LTC: return "litecoin";
    case C_DOGE: return "dogecoin";
    case C_DASH: return "dash";
    case C_MONERO: return "monero";
    case C_BCH: return "bitcoin_cash";
    default: return "unknown";
  }
}

/* *st gets the HTTP status (0 = no answer). A 404 is these explorers' "no
 * such address" (the address is in the PATH), so it counts as answered. */
static cJSON *http_json(http_client *h, const char *url, long *st) {
  http_response hr = {0};
  int hc = http_request(h, "GET", url, NULL, NULL, 0, 20000, 1, &hr);
  if (st) *st = hc == 0 ? hr.status : 0;
  cJSON *j = (hc == 0 && hr.status == 200 && hr.body) ? cJSON_Parse(hr.body) : NULL;
  http_response_free(&hr);
  return j;
}

/* Emit one per-chain balance item. `data` is owned and consumed here.
 * `amount_str` is a human balance string for the title (e.g. "0.5 BTC").
 * Returns 1 if emitted. */
static int emit_chain(intel_sink *sink, const char *chain, const char *addr,
                      const char *src, const char *url, const char *amount_str,
                      cJSON *data /*owned*/) {
  cJSON_AddStringToObject(data, "address", addr);
  cJSON_AddStringToObject(data, "crypto_type", chain);
  cJSON_AddStringToObject(data, "source", src);
  char *bj = cJSON_PrintUnformatted(data);

  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", "CRYPTO_TRACKER");
  cJSON_AddStringToObject(props, "entity", addr);
  cJSON_AddStringToObject(props, "chain", chain);
  cJSON_AddStringToObject(props, "record", "balance");
  cJSON_AddBoolToObject(props, "success", 1);
  cJSON_AddItemToObject(props, "confidence", cJSON_CreateNull());
  jo_props_absorb(props, bj); char *pj = cJSON_PrintUnformatted(props);

  char rk[320], title[360];
  snprintf(rk, sizeof rk, "crypto:%s:%s", chain, addr);
  snprintf(title, sizeof title, "%s balance %s", chain, amount_str);

  intel_item it = {0};
  it.remote_key      = rk;
  it.title           = title;
  it.body = bj;
  it.summary         = "crypto balance";
  it.link            = url;
  it.record_type     = "osint_service_result";
  it.properties_json = pj;
  it.tags_json       = "[\"osint-search\",\"CRYPTO_TRACKER\",\"balance\"]";
  int rc = sink->emit(sink, &it);

  free(bj); free(pj);
  cJSON_Delete(data); cJSON_Delete(props);
  return rc >= 0 ? 1 : 0;
}

/* Emit one per-transaction item from a BTC rawaddr tx object. Returns 1. */
static int emit_tx(intel_sink *sink, const char *chain, const char *addr,
                   cJSON *tx) {
  cJSON *hash = cJSON_GetObjectItem(tx, "hash");
  if (!hash || !hash->valuestring) return 0;

  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "hash", hash->valuestring);
  cJSON_AddStringToObject(data, "address", addr);
  cJSON_AddStringToObject(data, "crypto_type", chain);
  cJSON *res  = cJSON_GetObjectItem(tx, "result");      /* net effect, satoshi */
  cJSON *ntime = cJSON_GetObjectItem(tx, "time");
  cJSON *fee  = cJSON_GetObjectItem(tx, "fee");
  char iso[40] = {0};
  if (res && cJSON_IsNumber(res))
    cJSON_AddNumberToObject(data, "value_btc", res->valuedouble / 1e8);
  if (fee && cJSON_IsNumber(fee))
    cJSON_AddNumberToObject(data, "fee_btc", fee->valuedouble / 1e8);
  if (ntime && cJSON_IsNumber(ntime)) {
    time_t t = (time_t)ntime->valuedouble;
    /* Unrenderable upstream epoch: iso stays empty, so the "time" field is
     * omitted and published_at below degrades to NULL. */
    if (jo_time_fmt(t, "%Y-%m-%dT%H:%M:%SZ", iso, sizeof iso))
      cJSON_AddStringToObject(data, "time", iso);
  }
  char *bj = cJSON_PrintUnformatted(data);

  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", "CRYPTO_TRACKER");
  cJSON_AddStringToObject(props, "entity", addr);
  cJSON_AddStringToObject(props, "chain", chain);
  cJSON_AddStringToObject(props, "record", "transaction");
  cJSON_AddBoolToObject(props, "success", 1);
  cJSON_AddItemToObject(props, "confidence", cJSON_CreateNull());
  jo_props_absorb(props, bj); char *pj = cJSON_PrintUnformatted(props);

  char rk[160], title[200];
  snprintf(rk, sizeof rk, "tx:%s", hash->valuestring);
  snprintf(title, sizeof title, "%s tx %.16s…", chain, hash->valuestring);

  intel_item it = {0};
  it.remote_key      = rk;
  it.title           = title;
  it.body = bj;
  it.summary         = "crypto transaction";
  it.published_at    = iso[0] ? iso : NULL;
  it.record_type     = "osint_service_result";
  it.properties_json = pj;
  it.tags_json       = "[\"osint-search\",\"CRYPTO_TRACKER\",\"transaction\"]";
  int rc = sink->emit(sink, &it);

  free(bj); free(pj);
  cJSON_Delete(data); cJSON_Delete(props);
  return rc >= 0 ? 1 : 0;
}

/* blockchain.info rawaddr → records. Returns records emitted, 0 when the
 * answer carries no `final_balance` (an error object, a moved endpoint): that
 * is NOT a zero balance and must never become one. *txs_avail gets n_tx. */
static int btc_from_rawaddr(intel_sink *sink, const char *ts, const char *addr,
                            cJSON *j, long *txs_avail, int *txs_read) {
  cJSON *bal = cJSON_GetObjectItem(j, "final_balance");
  if (!bal || !cJSON_IsNumber(bal)) return 0;
  int emitted = 0;
  char amt[64];
  cJSON *ntx = cJSON_GetObjectItem(j, "n_tx");
  cJSON *data = cJSON_CreateObject();
  double btc = bal->valuedouble / 1e8;
  cJSON_AddNumberToObject(data, "balance_btc", btc);
  if (ntx && cJSON_IsNumber(ntx)) {
    cJSON_AddNumberToObject(data, "transaction_count", ntx->valuedouble);
    if (txs_avail) *txs_avail = (long)ntx->valuedouble;
  }
  jo_copy_num(data, j, "total_received");
  jo_copy_num(data, j, "total_sent");
  snprintf(amt, sizeof amt, "%.8f BTC", btc);
  emitted += emit_chain(sink, ts, addr, "Blockchain.info",
                        "https://blockchain.info/", amt, data);
  cJSON *txs = cJSON_GetObjectItem(j, "txs");
  if (txs && cJSON_IsArray(txs)) {
    int n = cJSON_GetArraySize(txs);
    if (txs_read) *txs_read = n;
    for (int i = 0; i < n; i++)
      emitted += emit_tx(sink, ts, addr, cJSON_GetArrayItem(txs, i));
  }
  return emitted;
}

/* BlockCypher /addrs/<a>: `balance` in the chain's base unit. 0 without one. */
static int from_blockcypher(intel_sink *sink, const char *ts, const char *addr,
                            cJSON *j, double unit, const char *bk, const char *sym) {
  cJSON *bal = cJSON_GetObjectItem(j, "balance");
  if (!bal || !cJSON_IsNumber(bal)) return 0;
  cJSON *data = cJSON_CreateObject();
  double v = bal->valuedouble / unit;
  cJSON_AddNumberToObject(data, bk, v);
  cJSON *ntx = cJSON_GetObjectItem(j, "n_tx");
  if (ntx && cJSON_IsNumber(ntx))
    cJSON_AddNumberToObject(data, "transaction_count", ntx->valuedouble);
  jo_copy_num(data, j, "total_received");
  jo_copy_num(data, j, "total_sent");
  char amt[64];
  snprintf(amt, sizeof amt, unit >= 1e18 ? "%.6f %s" : "%.8f %s", v, sym);
  return emit_chain(sink, ts, addr, "BlockCypher", "https://blockcypher.com/", amt, data);
}

/* AUDIT 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). Two defects of
 * the OSINTsaas original survived the port:
 *   - a blockchain.info answer WITHOUT final_balance still produced a
 *     "bitcoin balance 0.00000000 BTC" record (btc defaulted to 0);
 *   - Ethereum went to Etherscan's V1 endpoint keyless, which answers every
 *     address with a deprecation notice, so ETH addresses never resolved —
 *     and the run said nothing. OSINTsaas's own audit (§0c) names the
 *     BlockCypher ETH call as the one that works; it is the one used now,
 *     keyless, so no keyed endpoint is called unauthenticated.
 * A failed fetch where nothing was obtained returns -1 (not obtained), not 0
 * (looked, nothing there). Pinned by tests/unit/test_crypto_tracker.c. */
static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *addr = ctx->entity;
  if (!addr || !*addr) return 0;

  ctype_t t = detect_type(addr);
  const char *ts = type_str(t);
  char url[512];
  int emitted = 0, reached = 0;

  if (t == C_BTC) {
    snprintf(url, sizeof url, "https://blockchain.info/rawaddr/%s?limit=50", addr);
    long st = 0;
    cJSON *j = http_json(ctx->http, url, &st);
    if (st == 404) reached = 1;
    long avail = -1; int read = 0;
    if (j) {
      reached = 1;
      emitted += btc_from_rawaddr(sink, ts, addr, j, &avail, &read);
      cJSON_Delete(j);
      if (emitted > 0 && avail > read) {
        char scope[140]; snprintf(scope, sizeof scope, "btc-txs:%.120s", addr);
        jo_trunc_notice_scoped(sink, ctx->source_id ? ctx->source_id : "CRYPTO_TRACKER",
                               scope, "blockchain.info/rawaddr", read, avail,
                               "the address's most recent 50 transactions are read; "
                               "blockchain.info pages the rest by offset",
                               "BLOCKCHAIN_INFO and BLOCKCYPHER_ADDR read the address summary");
      }
    }
    if (emitted == 0) {
      snprintf(url, sizeof url,
        "https://api.blockcypher.com/v1/btc/main/addrs/%s", addr);
      cJSON *j2 = http_json(ctx->http, url, &st);
      if (st == 404) reached = 1;
      if (j2) {
        reached = 1;
        emitted += from_blockcypher(sink, ts, addr, j2, 1e8, "balance_btc", "BTC");
        cJSON_Delete(j2);
      }
    }
  } else if (t == C_ETH) {
    snprintf(url, sizeof url, "https://api.blockcypher.com/v1/eth/main/addrs/%s", addr + 2);
    long st = 0;
    cJSON *j = http_json(ctx->http, url, &st);
    if (st == 404) reached = 1;
    if (j) {
      reached = 1;
      emitted += from_blockcypher(sink, ts, addr, j, 1e18, "balance_eth", "ETH");
      cJSON_Delete(j);
    }
  } else if (t == C_LTC || t == C_DOGE || t == C_DASH) {
    const char *coin = (t == C_LTC) ? "ltc" : (t == C_DOGE) ? "doge" : "dash";
    const char *bk = (t == C_LTC) ? "balance_ltc"
                    : (t == C_DOGE) ? "balance_doge" : "balance_dash";
    const char *unit = (t == C_LTC) ? "LTC" : (t == C_DOGE) ? "DOGE" : "DASH";
    snprintf(url, sizeof url,
      "https://api.blockcypher.com/v1/%s/main/addrs/%s", coin, addr);
    long st = 0;
    cJSON *j = http_json(ctx->http, url, &st);
    if (st == 404) reached = 1;
    if (j) {
      reached = 1;
      emitted += from_blockcypher(sink, ts, addr, j, 1e8, bk, unit);
      cJSON_Delete(j);
    }
  } else {
    return 0;                                /* not an address this reads */
  }
  if (!reached) return -1;                   /* nothing answered: not obtained */
  return 0;
}

/* Every Bitcoin/Ethereum/… address lookup of the WHALE_ALERT fold
 * (whale_monitor.c) runs here. */
int jo_crypto_tracker_run(const source_ctx *ctx, intel_sink *sink) {
  return run(ctx, sink);
}

static const source_def crypto_tracker_def = {
  .id = "CRYPTO_TRACKER", .collector = "osint_" "economy",
  .name = "Crypto Tracker", .name_ja = "暗号資産追跡",
  .update_interval_sec = 0, .run = run,
  .category = "economy", .type = "api",
  .url = "internal://osint/crypto-tracker",
  .description = "Looks up crypto address balances via blockchain.info/BlockCypher/Etherscan",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(crypto_tracker_def)
