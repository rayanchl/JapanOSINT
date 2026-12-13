/* collectors/osint/sources/crypto_onchain.c — on-chain crypto OSINT, ported
 * from OSINTsaas whale_monitor.c (handle_defi_tracker / handle_exchange_flow)
 * onto the JapanOSINT source ABI. Pivots on an Ethereum address via Etherscan.
 *
 *   DEFI_TRACKER  — address balance + the size of its latest tx page
 *   EXCHANGE_FLOW — every transfer in/out (one item per tx, all pages)
 *
 * Etherscan API V2 (api.etherscan.io/v2/api?chainid=1…), key-gated on
 * ETHERSCAN_API_KEY: without it, one needs-credential notice and NO request.
 *
 * AUDIT 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). This file
 * carried the exact defect OSINTsaas removed its whale monitor for (OSINTsaas
 * AUDIT.md §0c): it called Etherscan's V1 endpoint, which now answers
 * HTTP 200 {"status":"0","message":"NOTOK","result":"You are using a
 * deprecated V1 endpoint…"}, never checked `status`, and ran strtod() on that
 * sentence — so with a key set, DEFI_TRACKER stored `balance_eth: 0` for
 * EVERY address as a record. Without a key it returned 0 silently, which
 * reads as "looked, nothing there". Now: V2; a balance is stored only when
 * status is "1" AND `result` is a decimal wei string (etherscan_wei_ok); any
 * other answer is a failed fetch (-1, which the dispatcher files as not
 * obtained), never a zero. ETHERSCAN_BALANCE (crypto_world4.c) and the
 * Ethereum half of WHALE_ALERT (whale_monitor.c) now run this code too.
 * Pinned by tests/unit/test_crypto_onchain.c. */
#include "source.h"
#include "core/httpclient.h"
#include "third_party/cJSON.h"
#include "lib/jocore.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include "_credential_notice.inc"

#define ETHERSCAN_V2 "https://api.etherscan.io/v2/api?chainid=1&module=account"
#define ETH_TX_PAGE  100
#define ETH_TX_MAX_PAGES 20  /* exhaustive-ok: page-walk runaway guard; hitting it files a collector-truncation-notice */

static int is_eth_addr(const char *s) {
  if (!s || strncmp(s, "0x", 2) != 0 || strlen(s) != 42) return 0;
  for (const char *p = s + 2; *p; p++) if (!isxdigit((unsigned char)*p)) return 0;
  return 1;
}

/* 1 when an Etherscan answer is a real wei balance: status "1" and a result
 * made of decimal digits only. The V1 deprecation notice, "Invalid API Key",
 * "Max rate limit reached" and an error object all fail this — they were the
 * text strtod() turned into a balance of 0. */
static int etherscan_wei_ok(const cJSON *j, const char **wei) {
  const char *st = jo_sv(j, "status");
  const char *r  = jo_sv(j, "result");
  if (!st || strcmp(st, "1") != 0 || !r || !*r) return 0;
  for (const char *p = r; *p; p++) if (!isdigit((unsigned char)*p)) return 0;
  if (wei) *wei = r;
  return 1;
}

/* The same test, for crypto_world4.c's other-chain balance rows: one
 * reading of what an Etherscan V2 balance answer is (2026-12-09). */
int jo_etherscan_wei_ok(const cJSON *j, const char **wei) {
  return etherscan_wei_ok(j, wei);
}

/* 1 when an Etherscan txlist answer is usable: status "1" with an array, or
 * the documented empty answer (status "0", message "No transactions found",
 * result []). Anything else (status "0" with a text result) is a refusal. */
static int etherscan_txlist_ok(const cJSON *j, const cJSON **arr) {
  const cJSON *r = cJSON_GetObjectItem(j, "result");
  const char *st = jo_sv(j, "status");
  if (!cJSON_IsArray(r) || !st) return 0;
  if (strcmp(st, "1") != 0) {
    const char *m = jo_sv(j, "message");
    if (!m || strcasecmp(m, "No transactions found") != 0 || cJSON_GetArraySize(r) != 0)
      return 0;
  }
  if (arr) *arr = r;
  return 1;
}

/* GET one Etherscan V2 account action. NULL on any failure; *status gets the
 * HTTP status (0 = no response). The URL carries the key: it is never logged
 * here, and the HTTP layer logs only what precedes the query string. */
static cJSON *etherscan(const source_ctx *ctx, const char *action, const char *addr,
                        const char *extra, const char *key, const char *tag,
                        long *status) {
  char url[640];
  snprintf(url, sizeof url, ETHERSCAN_V2 "&action=%s&address=%s%s&apikey=%s",
           action, addr, extra ? extra : "", key);
  const char *hdrs[] = { "Accept: application/json", NULL };
  char *body = jo_get_st(ctx, url, hdrs, tag, status);
  if (!body) return NULL;
  cJSON *j = cJSON_Parse(body);
  free(body);
  return j;
}

static int emit_one(intel_sink *sink, const char *addr, const char *service,
                    cJSON *data, const char *rk_suffix, const char *title) {
  char *bj = cJSON_PrintUnformatted(data);
  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", service);
  cJSON_AddStringToObject(props, "entity", addr);
  jo_props_absorb(props, bj);
  char *pj = cJSON_PrintUnformatted(props);
  char rk[200], tags[128];
  snprintf(rk, sizeof rk, "chain:%s:%s:%s", service, addr, rk_suffix);
  snprintf(tags, sizeof tags, "[\"osint-search\",\"%s\"]", service);
  intel_item it = {0};
  it.remote_key = rk; it.title = title; it.body = bj; it.summary = service;
  it.record_type = "osint_service_result"; it.properties_json = pj; it.tags_json = tags;
  int rc = sink->emit(sink, &it);
  free(bj); free(pj); cJSON_Delete(props);
  return rc >= 0 ? 1 : 0;
}

static const char *sid_or(const source_ctx *ctx, const char *dflt) {
  return ctx->source_id && *ctx->source_id ? ctx->source_id : dflt;
}

static int defi_run(const source_ctx *ctx, intel_sink *sink) {
  const char *addr = ctx->entity;
  if (!is_eth_addr(addr)) return 0;              /* not this service's type */
  const char *svc = sid_or(ctx, "DEFI_TRACKER");
  const char *key = jo_env("ETHERSCAN_API_KEY");
  if (!key) return jo_needs_credential(sink, svc, "Etherscan (address balance)",
                                       (const char *const[]){"ETHERSCAN_API_KEY", NULL},
                                       "https://api.etherscan.io/v2/api",
                                       "free account at etherscan.io");
  long st = 0;
  cJSON *bal = etherscan(ctx, "balance", addr, "&tag=latest", key, svc, &st);
  if (!bal) return jo_fail_rc(st, 0);
  const char *wei = NULL;
  if (!etherscan_wei_ok(bal, &wei)) {
    /* An answer that is not a balance is not a balance of zero. */
    fprintf(stderr, "[%s] Etherscan answered status=%s message=%s — no balance stored\n",
            svc, jo_sv(bal, "status") ? jo_sv(bal, "status") : "?",
            jo_sv(bal, "message") ? jo_sv(bal, "message") : "?");
    cJSON_Delete(bal);
    return -1;
  }
  /* exhaustive-ok: one page only, for the size of the latest page beside the
   * balance; EXCHANGE_FLOW walks every page and emits the transactions. */
  cJSON *tx = etherscan(ctx, "txlist", addr, "&sort=desc&page=1&offset=100", key, svc, &st);  /* exhaustive-ok: activity count for the balance record; EXCHANGE_FLOW emits the txs */
  const cJSON *txr = NULL;
  int have_tx = tx && etherscan_txlist_ok(tx, &txr);

  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "source", "api.etherscan.io");
  cJSON_AddStringToObject(data, "address", addr);
  cJSON_AddStringToObject(data, "balance_wei", wei);
  cJSON_AddNumberToObject(data, "balance_eth", (double)(strtold(wei, NULL) / 1e18L));
  if (have_tx) cJSON_AddNumberToObject(data, "latest_page_tx_count", cJSON_GetArraySize(txr));
  char title[128]; snprintf(title, sizeof title, "On-chain profile — %s", addr);
  int e = emit_one(sink, addr, svc, data, "summary", title);
  cJSON_Delete(data);
  cJSON_Delete(bal);
  if (tx) cJSON_Delete(tx);
  (void)e;                     /* a sink refusal is the sink's to report */
  return 0;
}

/* Every transaction of an Ethereum address, newest first. Exposed for the
 * WHALE_ALERT fold (whale_monitor.c), so an address's transfers are read by
 * ONE implementation. */
int jo_eth_txlist_run(const source_ctx *ctx, intel_sink *sink) {
  const char *addr = ctx->entity;
  if (!is_eth_addr(addr)) return 0;
  const char *svc = sid_or(ctx, "EXCHANGE_FLOW");
  const char *key = jo_env("ETHERSCAN_API_KEY");
  if (!key) return jo_needs_credential(sink, svc, "Etherscan (address transactions)",
                                       (const char *const[]){"ETHERSCAN_API_KEY", NULL},
                                       "https://api.etherscan.io/v2/api",
                                       "free account at etherscan.io");
  int emitted = 0, page, capped = 0, failed_page = 0;
  long st = 0;
  for (page = 1; page <= ETH_TX_MAX_PAGES; page++) {
    char extra[64];
    snprintf(extra, sizeof extra, "&sort=desc&page=%d&offset=%d", page, ETH_TX_PAGE);
    cJSON *tx = etherscan(ctx, "txlist", addr, extra, key, svc, &st);
    const cJSON *txr = NULL;
    if (!tx || !etherscan_txlist_ok(tx, &txr)) {
      if (tx) cJSON_Delete(tx);
      failed_page = page;
      break;
    }
    int n = cJSON_GetArraySize(txr);
    const cJSON *t;
    cJSON_ArrayForEach(t, txr) {
      const char *hash = jo_sv(t, "hash"), *from = jo_sv(t, "from");
      const char *val = jo_sv(t, "value");
      if (!hash) continue;
      int outgoing = from && strcasecmp(from, addr) == 0;
      cJSON *data = cJSON_Duplicate(t, 1);           /* the whole tx (rule 2) */
      cJSON_AddStringToObject(data, "source", "api.etherscan.io");
      cJSON_AddStringToObject(data, "direction", outgoing ? "out" : "in");
      if (val && *val && strspn(val, "0123456789") == strlen(val))
        cJSON_AddNumberToObject(data, "value_eth", (double)(strtold(val, NULL) / 1e18L));
      char title[160]; snprintf(title, sizeof title, "Flow %s — %.10s…", outgoing ? "out" : "in", hash);
      emitted += emit_one(sink, addr, svc, data, hash, title);
      cJSON_Delete(data);
    }
    cJSON_Delete(tx);
    if (n < ETH_TX_PAGE) break;                  /* short page = upstream exhausted */
    if (page == ETH_TX_MAX_PAGES) capped = 1;
  }
  if (failed_page == 1) return st == 200 ? -1 : jo_fail_rc(st, 0);  /* nothing obtained */
  if (failed_page || capped) {
    char scope[96];
    snprintf(scope, sizeof scope, "eth-txlist:%s", addr);
    jo_trunc_notice_scoped(sink, svc, scope, "api.etherscan.io/v2/api?action=txlist",
                           emitted, -1,
                           failed_page ? "a later page of the Etherscan txlist walk failed"
                                       : "the Etherscan txlist walk hit its runaway guard",
                           failed_page ? "re-run the query"
                                       : "raise ETH_TX_MAX_PAGES in crypto_onchain.c");
  }
  return 0;
}

static int flow_run(const source_ctx *ctx, intel_sink *sink) {
  return jo_eth_txlist_run(ctx, sink);
}

/* The balance reading, exposed so ETHERSCAN_BALANCE (crypto_world4.c) is the
 * same implementation rather than a second V1 copy (audit 2026-12-07). */
int jo_eth_balance_run(const source_ctx *ctx, intel_sink *sink) {
  return defi_run(ctx, sink);
}

static const source_def defi_def = {
  .id = "DEFI_TRACKER", .collector = "osint_" "investigation", .name = "DeFi/On-chain Tracker", .run = defi_run,
  .category = "investigation", .type = "api", .url = "https://api.etherscan.io/",
  .description = "Ethereum address balance + recent activity via Etherscan (requires ETHERSCAN_API_KEY).",
  .free_tier = 0,
};
REGISTER_SOURCE(defi_def)

static const source_def flow_def = {
  .id = "EXCHANGE_FLOW", .collector = "osint_" "investigation", .name = "Exchange Flow", .run = flow_run,
  .category = "investigation", .type = "api", .url = "https://api.etherscan.io/",
  .description = "Recent in/out transfers for an Ethereum address (requires ETHERSCAN_API_KEY).",
  .free_tier = 0,
};
REGISTER_SOURCE(flow_def)
