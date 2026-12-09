/* collectors/osint/sources/address_resolver.c
 * OSINT service — ADDRESS_RESOLVER. Once a byte-for-byte copy of geocoding.c
 * (both ports of OSINTsaas osint_tools/geo_osint.c, differing only in the service
 * name they printed).
 *
 * FOLDED, 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv): the row stays
 * registered under its own id, card and description (rule 1b), and runs the
 * ONE implementation in geocoding.c, so a fix lands once. All three copies
 * returned 0 on a refused Nominatim fetch ("no such place"); the one
 * implementation now returns -1.
 */
#include "source.h"

int jo_geocode_svc(const source_ctx *ctx, intel_sink *sink, const char *svc);  /* geocoding.c */

static int run_addr(const source_ctx *ctx, intel_sink *sink) {
  return jo_geocode_svc(ctx, sink, "ADDRESS_RESOLVER");
}

static const source_def address_resolver_def = {
  .id = "ADDRESS_RESOLVER", .collector = "osint_" "geospatial",
  .name = "Address Resolver", .name_ja = "住所解決",
  .update_interval_sec = 0, .run = run_addr,
  .category = "geospatial", .type = "api",
  .url = "internal://osint/address-resolver",
  .description = "Resolves an address to coordinates via OSM Nominatim geocoding",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(address_resolver_def)
