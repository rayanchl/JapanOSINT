/* collectors/osint/sources/sanctions_check.c
 * OSINT service — SANCTIONS_CHECK, once a port of OSINTsaas
 * osint_tools/sanctions_check.c (handle_sanctions_check → sanctions_check).
 * On-demand (interval 0); ctx->entity = a person/company name.
 *
 * FOLDED, 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). The port
 * asked api.opensanctions.org/search/default and /search/peps WITHOUT a key —
 * its own comment recorded that the API answers 401 "No API key provided"
 * since 2026-07 — and on that refusal returned 0 with nothing stored. Through
 * the dispatcher that is `error=no_data`: a sanctions screen that reached no
 * list reading exactly like one that found no match. It is the defect
 * OSINTsaas's own audit found in the original (AUDIT.md §0g: CLEAR at
 * confidence 85 without reaching a list), surviving the port in a quieter
 * form. Measured 2026-12-07 for "Vladimir Putin": hosts=1 hosts_ok=0,
 * records=0, error=no_data.
 *
 * It was also the third copy of one reading: WATCHLIST_CHECK_NEW
 * (pep_watchlist.c) and OPENSANCTIONS (sanctions_world2.c) ask the same
 * endpoint the same question. The row stays registered (rule 1b) and runs
 * the one implementation, jo_opensanctions_search() in pep_watchlist.c:
 * keyed (a needs-credential notice without OPENSANCTIONS_API_KEY, no
 * request), -1 when the list was not reached, every match whole and every
 * page read. PEP-only screening is PEP_CHECK and OS_PEPS.
 * Pinned by tests/unit/test_pep_watchlist.c. */
#include "source.h"

int jo_opensanctions_search(const source_ctx *ctx, intel_sink *sink,
                            const char *service, const char *extra);  /* pep_watchlist.c */

static int run(const source_ctx *ctx, intel_sink *sink) {
  return jo_opensanctions_search(ctx, sink, "SANCTIONS_CHECK", NULL);
}

static const source_def sanctions_check_def = {
  .id = "SANCTIONS_CHECK", .collector = "osint_" "government",
  .name = "Sanctions Check", .name_ja = "制裁チェック",
  .update_interval_sec = 0, .run = run,
  .category = "government", .type = "api",
  .url = "internal://osint/sanctions-check",
  .description = "Screen a name/entity against sanctions lists.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(sanctions_check_def)
