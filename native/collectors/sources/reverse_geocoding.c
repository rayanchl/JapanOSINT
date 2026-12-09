/* collectors/osint/sources/reverse_geocoding.c
 * OSINT service — REVERSE_GEOCODING. Once a byte-for-byte copy of geocoding.c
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

static int run_revgeo(const source_ctx *ctx, intel_sink *sink) {
  return jo_geocode_svc(ctx, sink, "REVERSE_GEOCODING");
}

static const source_def reverse_geocoding_def = {
  .id = "REVERSE_GEOCODING", .collector = "osint_" "geospatial",
  .name = "Reverse Geocoding", .name_ja = "逆ジオコーディング",
  .update_interval_sec = 0, .run = run_revgeo,
  .category = "geospatial", .type = "api",
  .url = "internal://osint/reverse-geocoding",
  .description = "Resolve coordinates to a place or address.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(reverse_geocoding_def)
