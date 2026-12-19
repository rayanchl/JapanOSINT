/* core/conflict_zones.h — conflict zones DERIVED from stored, measured event
 * records (no hand-placed anchor, no editorial list).
 *
 * INPUT (what the engine already stored, over a trailing window):
 *   - gdelt-events rows with quad_class 4 ("material conflict": CAMEO root
 *     codes 18-20 — assault, fight, mass violence) whose ActionGeo_Type is 3
 *     or 4 (a US or world CITY/landmark). Country- and ADM1-level geocodes
 *     (types 1, 2, 5) are centroids of whole areas and are left out: they
 *     would pile a country's every event onto one cell;
 *   - ucdp-ged-candidate rows with where_prec 1-3 (exact place, within 25 km,
 *     or second-order admin area);
 *   - acled-events rows with geo_precision 1-2 (town, or near a town).
 *   An event's time is its published_at (GDELT: DATEADDED; UCDP/ACLED: the
 *   event date).
 *
 * METHOD (stated in every feature as `method`):
 *   1. bin every event into a cell_deg x cell_deg lat/lon grid cell;
 *   2. a cell is HOT when it holds >= min_events events in the window;
 *   3. hot cells that touch (8-neighbour) form one zone;
 *   4. the zone's geometry is the union of its cells, as a MultiPolygon of
 *      the cell squares — the grid itself, not a drawn outline.
 * Each zone carries event_count, cells, per-source counts, first/last event
 * time, the window, the parameters, an event-weighted centroid, the
 * countries its cells' centres fall in (core/countrygeo), up to
 * CZ_SAMPLE_UIDS event uids (newest first), and headlines: stored
 * news-geotagged / telegram-geotagged rows placed inside one of the zone's
 * cells within the window (newest CZ_HEADLINES, plus the total). A news row
 * placed at a COUNTRY centroid (geo_precision "country": the story named only
 * the country) is not a place inside a zone and is never a headline. */
#ifndef JO_CONFLICT_ZONES_H
#define JO_CONFLICT_ZONES_H
#include "db.h"
#include "../third_party/cJSON.h"
#include <time.h>

#define CZ_SAMPLE_UIDS 10
#define CZ_HEADLINES 5

typedef struct {
  int    window_days;   /* default 7                                         */
  double cell_deg;      /* default 0.5                                       */
  int    min_events;    /* default 5                                         */
  time_t now;           /* window end; 0 = time(NULL)                        */
} cz_params;

typedef struct {
  long events_read;     /* rows that passed the filters and were binned      */
  long by_source[3];    /* gdelt-events, ucdp-ged-candidate, acled-events    */
  int  hot_cells, zones;
} cz_stats;

void cz_params_default(cz_params *p);

/* GeoJSON Feature array (caller cJSON_Delete()s), one per zone, largest
 * event_count first. NULL only on a database error. */
cJSON *cz_build(db_handle *db, const cz_params *p, cz_stats *st);

/* The method sentence a feature carries, for the parameters given. */
void cz_method(const cz_params *p, char *out, size_t cap);

#endif
