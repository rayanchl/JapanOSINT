/* collectors/sources/world_geotag.inc — place a text record on the map by the
 * place it NAMES (OSIRIS alert-places, ported onto core/worldplaces.h).
 *
 * A sink wrapper: every item a collector emits passes through, and an item
 * that carries no geometry of its own but whose title/summary names a town or
 * country on the GeoNames list gets that place's point. The record says so in
 * properties.geo_basis ("place name in text: <name>, <country>") and carries
 * the matched place under properties.geo_place, because the point is DERIVED
 * from a name, never a measured location. No match = no geometry: a record is
 * never given a default point (rule 1). Notice rows (collector-*) and items
 * that already have geometry pass through untouched. */
#ifndef JO_WORLD_GEOTAG_INC
#define JO_WORLD_GEOTAG_INC
#include "source.h"

typedef struct world_geotag_sink {
  intel_sink        base;     /* hand &w.base to the collector               */
  intel_sink       *inner;
  const source_ctx *ctx;
  int               tagged;   /* items placed by name this run               */
  int               seen;     /* items that passed through                   */
} world_geotag_sink;

void world_geotag_sink_init(world_geotag_sink *w, const source_ctx *ctx,
                            intel_sink *inner);

/* rss_collect() through the geotagging sink. Same return contract. */
int rss_collect_geo(const source_ctx *ctx, intel_sink *sink, const char *url,
                    const char *lang, const char *tags_json);

/* An RSS row whose items are geotagged by the places they name. Same
 * arguments as RSSX in _source_macros.inc. */
#define RSS_GEO(SYM, ID, NAME, NAMEJA, COLL, CAT, URL, LANG, TAGS, IVAL, DESC) \
  static int run_##SYM(const source_ctx *c, intel_sink *s) {                 \
    int n = rss_collect_geo(c, s, URL, LANG, TAGS); return n < 0 ? -1 : 0; } \
  static const source_def SYM = {                                           \
    .id = ID, .collector = COLL, .engine = "rss", .name = NAME,             \
    .name_ja = NAMEJA, .update_interval_sec = IVAL, .run = run_##SYM,        \
    .category = CAT, .type = "web_request", .url = URL,                      \
    .description = DESC, .layer = NULL, .free_tier = 1 };                    \
  REGISTER_SOURCE(SYM)


/* RSS() (in _source_macros.inc) with geotagging: for files that fix COLL and
 * INTERVAL as object macros for the whole file. */
#define RSSG(SYM, ID, NAME, NAMEJA, CAT, URL, LANG, TAGS, DESC)              \
  RSS_GEO(SYM, ID, NAME, NAMEJA, COLL, CAT, URL, LANG, TAGS, INTERVAL, DESC)
#endif
