/* collectors/osint/sources/company_lookup.c
 * OSINT service — COMPANY_LOOKUP (once a port of OSINTsaas's
 * osint_dispatcher.c row {SERVICE_COMPANY_LOOKUP, handle_company_lookup}).
 * Entity = company name.
 *
 * FOLDED, 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). The port
 * called OpenCorporates v0.4 companies/search WITHOUT a token. OpenCorporates
 * closed that tier in 2026-07 (401 "Invalid Api Token"); the port's own
 * comment said so, logged a line, and returned 0 — which the dispatcher
 * reports as `error=no_data`, "no such company", for a register it never
 * reached (measured 2026-12-07 for "Toyota": hosts_ok=0). The same search is
 * the keyed OPENCORPORATES row (corporate_world2.c). The row stays registered
 * (rule 1b) and runs that implementation: a needs-credential notice and no
 * request without OPENCORPORATES_API_KEY, -1 when the register refused, and
 * every company whole. */
#include "source.h"

int jo_opencorporates_search(const source_ctx *ctx, intel_sink *sink, const char *svc);  /* corporate_world2.c */

static int run(const source_ctx *ctx, intel_sink *sink) {
  return jo_opencorporates_search(ctx, sink, "COMPANY_LOOKUP");
}

static const source_def company_lookup_def = {
  .id = "COMPANY_LOOKUP", .collector = "osint_" "government",
  .name = "Company Lookup", .name_ja = "企業検索",
  .update_interval_sec = 0, .run = run,
  .category = "government", .type = "api",
  .url = "internal://osint/company-lookup",
  .description = "Queries OpenCorporates for company registration records",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(company_lookup_def)
