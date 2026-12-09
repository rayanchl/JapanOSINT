/* collectors/osint/sources/ip_reputation.c
 * OSINT service — IP_REPUTATION. On-demand (interval 0); ctx->entity = an IP.
 * Sources: AbuseIPDB (ABUSEIPDB_API_KEY) and IPQualityScore
 * (IPQUALITYSCORE_KEY, or IPQS_API_KEY as this row used to read it).
 *
 * FUSED, 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). This was a
 * port of OSINTsaas's ip_reputation.c — the module whose use-after-free
 * segfaulted on 8.8.8.8 and which scored an IP 100 ("clean") when neither
 * source answered (OSINTsaas AUDIT.md §0g.2). The port had neither defect,
 * but it was a second copy of two calls ABUSEIPDB_CHECK and IPQUALITYSCORE_IP
 * (ipthreat_world2.c) already make, and it inherited the copy's silences:
 *   - with neither key set it returned 0 and said nothing, so "not assessed"
 *     read as "no reputation data" (measured 2026-12-07 for 8.8.8.8:
 *     hosts=0, records=0, error=no_data);
 *   - a refused or failed call returned 0 as well;
 *   - it set `high_risk_country` from an eight-entry country list typed into
 *     this file — an editorial judgement stored beside fetched measurements.
 * The row stays registered (rule 1b) and runs the ONE implementation of each
 * call: needs-credential notices when a key is missing, -1 when every
 * configured upstream failed, the whole answer of each stored (the AbuseIPDB
 * reading now asks `&verbose` and keeps every report, which this copy
 * summarised into category counts). A private or invalid IP is not looked up.
 * Pinned by tests/unit/test_ip_reputation.c. */
#include "source.h"
#include "lib/jocore.h"
#include <arpa/inet.h>
#include <stdint.h>
#include <string.h>

int jo_abuseipdb_check_run(const source_ctx *ctx, intel_sink *sink);  /* ipthreat_world2.c */
int jo_ipqs_run(const source_ctx *ctx, intel_sink *sink);             /* ipthreat_world2.c */

static int is_private_ip(const char *ip) {
  struct in_addr a;
  if (inet_pton(AF_INET, ip, &a) != 1) return 0;
  uint32_t n = ntohl(a.s_addr);
  if ((n & 0xFF000000) == 0x0A000000) return 1;
  if ((n & 0xFFF00000) == 0xAC100000) return 1;
  if ((n & 0xFFFF0000) == 0xC0A80000) return 1;
  if ((n & 0xFF000000) == 0x7F000000) return 1;
  return 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *ip = ctx->entity;
  if (!ip || !*ip) return 0;
  struct in_addr a4;
  struct in6_addr a6;
  int is4 = (inet_pton(AF_INET, ip, &a4) == 1);
  int is6 = (inet_pton(AF_INET6, ip, &a6) == 1);
  if (!is4 && !is6) return 0;              /* not an IP: not looked up */
  if (is4 && is_private_ip(ip)) return 0;  /* private IP: nothing to ask */

  int n = 0, failed = 0;
  jo_acc(jo_abuseipdb_check_run(ctx, sink), &n, &failed);
  jo_acc(jo_ipqs_run(ctx, sink), &n, &failed);
  return (failed && n == 0) ? -1 : 0;
}

static const source_def ip_reputation_def = {
  .id = "IP_REPUTATION", .collector = "osint_" "cyber",
  .name = "IP Reputation", .name_ja = "IP評価",
  .update_interval_sec = 0, .run = run,
  .category = "cyber", .type = "api",
  .url = "internal://osint/ip-reputation",
  .description = "Score IP reputation via AbuseIPDB and IPQualityScore.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(ip_reputation_def)
