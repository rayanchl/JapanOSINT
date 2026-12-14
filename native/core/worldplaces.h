/* core/worldplaces.h — the GeoNames place index (OSIRIS "places", ported).
 *
 * WHAT IT IS. An in-memory index of every town GeoNames lists with 5,000
 * people or more (cities5000), plus each country and first-level region
 * placed at the spherical middle of its towns. It is built from the rows the
 * `world-geonames-places` feed stored (collectors/sources/world_places.c),
 * never from a file shipped in the tree: no fetch, no index (rule 1). Places ©
 * GeoNames, CC BY 4.0 (https://www.geonames.org).
 *
 * WHO USES IT.
 *   - /api/world/places/{nearest,search,country} and /api/world/dossier
 *     (core/worldapi.c);
 *   - collectors that geotag free text (news, Telegram): a headline naming a
 *     town gets that town's point, and the record says so in
 *     properties.geo_basis — a point derived from a place NAME, never a
 *     measured location.
 *
 * Thread-safe: the index is built once (and rebuilt when the feed has stored
 * a newer edition) under a mutex, then read lock-free through a refcount. */
#ifndef JO_WORLDPLACES_H
#define JO_WORLDPLACES_H

#include <stddef.h>
#include "db.h"

typedef struct worldplaces_hit {
  char   name[128];
  char   region[128];        /* first-level region name, "" when unknown   */
  char   country[96];        /* country name, "" when unknown              */
  char   country_code[4];    /* ISO-3166 alpha-2                            */
  char   kind[12];           /* "city" | "region" | "country"              */
  char   feature_code[12];   /* GeoNames feature code (PPLA, PPLC, …)      */
  long   geonameid;          /* 0 for a derived country/region point       */
  long   population;
  double lat, lon;
  double distance_km;        /* nearest(): from the query point; else 0     */
  int    capital;            /* 1 = PPLC                                    */
} worldplaces_hit;

/* Rows indexed, or 0 when the feed has stored nothing yet (an honest empty:
 * the caller says "place index not loaded", never guesses). */
int worldplaces_size(db_handle *db);

/* The town a point is in, within max_km (<= 0 → 50 km): nearest by distance
 * weighed against size (km / cbrt(population)), so central Paris is Paris and
 * not its 4th arrondissement. Returns 1 and fills *out, 0 when none. */
int worldplaces_nearest(db_handle *db, double lat, double lon, double max_km,
                        worldplaces_hit *out);

/* Prefix/word search over names (case and accents aside, via GeoNames'
 * asciiname): exact first, then prefix, then a word inside the name; larger
 * first, or — with has_near — weighted by distance to (near_lat, near_lon).
 * Fills up to `cap` hits; returns how many. */
int worldplaces_search(db_handle *db, const char *q, int has_near,
                       double near_lat, double near_lon,
                       worldplaces_hit *out, int cap);

/* Geotag free text: the most specific, most populous place whose name
 * appears in `text` as a whole word (countries and towns of >= 100,000
 * people; a town name that is also a common English word is not matched).
 * Returns 1 and fills *out, 0 when nothing matched. */
int worldplaces_geotag_text(db_handle *db, const char *text,
                            worldplaces_hit *out);

/* The country row the feed stored from GeoNames countryInfo.txt for an ISO-2
 * code, as a malloc'd JSON object (every column, named), or NULL. */
char *worldplaces_country_info_json(db_handle *db, const char *iso2);

/* Drop the index so the next call rebuilds it (tests, and the feed after it
 * stores a new edition). */
void worldplaces_invalidate(void);

#endif
