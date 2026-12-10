/* collectors/osint/sources/whale_monitor.c
 * OSINT service — WHALE_ALERT, once a port of OSINTsaas osint_tools/
 * whale_monitor.c (whale_monitor → handle_whale_alert). On-demand
 * (interval 0); ctx->entity = a wallet address.
 *
 * FOLDED, 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). OSINTsaas
 * REMOVED this module (its AUDIT.md §0c): it reported `balance_eth: 0` for any
 * address by running atof() on Etherscan's V1 deprecation notice, and set
 * success unconditionally. The JapanOSINT port had already added a status
 * check, so it did not store the zero — but what it stored instead was worse
 * for an entity pivot, and is what this fold removes:
 *
 *   - for anything that was not an address (a name, a word, "Toyota"), it
 *     stored the whole DeFiLlama protocol list and Bitcoin's network-wide
 *     statistics: 9,197 records on 2026-12-07, every one attributed to the
 *     query and none of them about it — the confident wrong answer rule 4d
 *     names;
 *   - for a Bitcoin address it stored only those network statistics, which
 *     say nothing about the address;
 *   - for an Ethereum address it called Etherscan V1 keyless, which answers
 *     every address with the deprecation notice, so it stored nothing and said
 *     nothing; the same balance and transfers were already read by
 *     CRYPTO_TRACKER and EXCHANGE_FLOW, the latter the same Etherscan call;
 *   - the Whale Alert feed it read for non-addresses is the last 24 h of large
 *     transfers ACROSS ALL CHAINS — not an answer about any entity either.
 *
 * The row stays registered (rule 1b) and is now the address readings that
 * already exist, so each upstream is read by ONE implementation:
 * CRYPTO_TRACKER (crypto_tracker.c, keyless: balance and recent transactions
 * for BTC/ETH/LTC/DOGE/DASH) and, for an Ethereum address, EXCHANGE_FLOW's
 * transfer walk (crypto_onchain.c, Etherscan V2, needs ETHERSCAN_API_KEY and
 * says so). A value that is not an address is not looked up.
 * Pinned by tests/unit/test_whale_monitor.c. */
#include "source.h"
#include <string.h>

int jo_crypto_tracker_run(const source_ctx *ctx, intel_sink *sink);  /* crypto_tracker.c */
int jo_eth_txlist_run(const source_ctx *ctx, intel_sink *sink);      /* crypto_onchain.c */

/* An address shape CRYPTO_TRACKER reads; same prefixes as its detect_type(). */
static int looks_like_address(const char *q) {
  size_t len = q ? strlen(q) : 0;
  if (len < 26 || len > 110) return 0;
  for (size_t i = 0; i < len; i++)
    if (!((q[i] >= '0' && q[i] <= '9') || (q[i] >= 'a' && q[i] <= 'z') ||
          (q[i] >= 'A' && q[i] <= 'Z'))) return 0;
  if (!strncmp(q, "0x", 2)) return len == 42;
  return strchr("13bLMDXqp48l", q[0]) != NULL;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *q = ctx->entity;
  if (!looks_like_address(q)) return 0;        /* not an address: not looked up */
  int rc = jo_crypto_tracker_run(ctx, sink);
  if (!strncmp(q, "0x", 2)) {
    int r2 = jo_eth_txlist_run(ctx, sink);
    if (rc < 0 && r2 < 0) return -1;
    return 0;
  }
  return rc;
}

static const source_def whale_monitor_def = {
  .id = "WHALE_ALERT", .collector = "osint_" "economy",
  .name = "Crypto Whale Monitor", .name_ja = "暗号資産ホエール監視",
  .update_interval_sec = 0, .run = run,
  .category = "economy", .type = "api",
  .url = "internal://osint/whale-alert",
  .description = "Balance and transfers of a crypto wallet address (Bitcoin, "
                 "Ethereum, Litecoin, Dogecoin, Dash).",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(whale_monitor_def)
