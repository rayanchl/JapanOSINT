/* core/layer_country.h — which countries a map layer's records fall in.
 *
 * Two halves:
 *   - REFRESH (the `layer-country-tally` _maint pod): one GROUP BY over the
 *     geocoded intel_items rows, bucketed to 0.01° cells (~1 km), each cell
 *     resolved once with core/countrygeo.h's point rule, the result stored
 *     per (source_id, record_type, cc) in geo_country_tally. Never per request.
 *   - DECIDE (GET /api/layers): a layer's per-country counts -> its
 *     `countries` list and `global` flag, by the rule below. Pure; unit-tested.
 *
 * THE RULE (also in core/layers.def's header):
 *   share(cc) = records in cc / all geocoded records of the layer
 *   countries = every cc with share >= LC_MIN_SHARE (1%), largest first
 *   global    = at least LC_GLOBAL_MIN_COUNTRIES (8) countries reach 1%,
 *               OR at least LC_GLOBAL_SEA_SHARE (20%) of the records lie on
 *               the high seas (no country within 200 nmi)
 *   A layer with no geocoded record has no data to derive from: its countries
 *   fall back to the ISO prefix its member source ids DECLARE (`jp-…`,
 *   `JP_…`, `JPN_…`: see layer_country_id_prefix) when every prefixed member
 *   agrees on one country, basis "id-prefix"; otherwise countries [] and
 *   global false, basis "none" — unknown, never guessed. */
#ifndef JO_LAYER_COUNTRY_H
#define JO_LAYER_COUNTRY_H

#include "db.h"

#define LC_MIN_SHARE             0.01
#define LC_GLOBAL_MIN_COUNTRIES  8
#define LC_GLOBAL_SEA_SHARE      0.20
#define LC_MAX_COUNTRIES         64

typedef struct { char cc[4]; long long n; } lc_count;   /* cc "" = high seas */

typedef struct {
  int ncountries;
  char countries[LC_MAX_COUNTRIES][4];   /* largest share first             */
  int global;
  long long total;
} lc_scope;

/* counts may repeat a cc (summed). */
void layer_country_decide(const lc_count *counts, int n, lc_scope *out);

/* ISO alpha-2 a source id declares by prefix, or NULL:
 *   the jurisdiction token in the first two id tokens after a batch prefix
 *   (JO58_AGS_US_…, jp-…, UK_…, JPKEIZAI_…), or an upper alpha-3 (JPN_…) —
 *   the convention tools/batch_exclusions.py country_of() already reads —
 * accepted only when the code is in the country table AND is not one of the
 * two-letter English words ids also start with (is-, it-, in-, no-, …) —
 * those are never read as countries. Returns static storage. */
const char *layer_country_id_prefix(const char *source_id);

/* Recompute geo_country_tally. Returns 0 on success; *cells and *rows (optional)
 * get the distinct cells resolved and the tally rows written. */
int layer_country_refresh(db_handle *db, long *cells, long *rows);

#endif
