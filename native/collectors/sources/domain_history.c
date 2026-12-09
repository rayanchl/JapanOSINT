/* collectors/osint/sources/domain_history.c
 * OSINT service — DOMAIN_HISTORY. Once a byte-for-byte copy of domain_age.c
 * (both ports of OSINTsaas osint_tools/domain_age.c, differing only in the service
 * name they printed).
 *
 * FOLDED, 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv): the row stays
 * registered under its own id, card and description (rule 1b), and runs the
 * ONE implementation in domain_age.c, so a fix lands once. Both copies
 * returned 0 on a refused RDAP fetch; the one implementation returns -1 unless
 * rdap.org said the domain is unknown.
 */
#include "source.h"

int jo_domain_age_svc(const source_ctx *ctx, intel_sink *sink, const char *svc,
                      const char *prefix);  /* domain_age.c */

static int run_hist(const source_ctx *ctx, intel_sink *sink) {
  return jo_domain_age_svc(ctx, sink, "DOMAIN_HISTORY", "domainhist");
}

static const source_def domain_history_def = {
  .id = "DOMAIN_HISTORY", .collector = "osint_" "cyber",
  .name = "Domain History", .name_ja = "ドメイン履歴",
  .update_interval_sec = 0, .run = run_hist,
  .category = "cyber", .type = "api",
  .url = "internal://osint/domain-history",
  .description = "Report domain registration/expiry history from RDAP.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(domain_history_def)
