/* core/world_digest.h — GET /api/world/digest: a periodic digest computed
 * from what the engine STORED, for one country (default) or the country and
 * its neighbours, over a trailing window. Replaces OSIRIS's keyword "alert
 * digest": nothing here is classified by keyword or written by hand; every
 * line is a count of stored rows and the uids it counted.
 *
 *   GET /api/world/digest?country=JP[&scope=country|neighbours]
 *                         [&window=24h|7d|<N>h|<N>d][&per_section=5]
 *
 * Sections are fixed sets of map layers (core/layers.def), named in the
 * response:
 *   alerts   disaster-alerts, weather-alerts, emergency, jp-jpcert
 *   hazards  earthquakes, natural-events, volcanoes, wildfires, floods,
 *            jma-hazard-data, jma-seismic-data
 *   conflict conflict-zones, conflict-events, conflict-frontlines
 *   news     news-geotagged, telegram-geotagged, jp-local-news
 * A row counts when its source belongs to one of those layers, it is
 * geocoded, the point falls in a scope country (core/countrygeo's rule:
 * inside the polygon, else the nearest coast within 200 nmi) and its time —
 * strftime of COALESCE(published_at, fetched_at) — is inside the window.
 *
 * Shape:
 * { country, scope:[cc…], scope_mode, window:{from,to,hours,bucket},
 *   derived_from: N, basis: "...", method: "...",
 *   sections:[{ id, label, count,
 *               layers:[{layer,name,count,newest_at,uids:[…]}],
 *               buckets:[{start,count}],
 *               items:[{uid,source_id,layer,title,link,published_at,
 *                       record_type,lat,lon,country}] }],
 *   scanned, scan_truncated, generated }
 * `items` are the section's newest per_section rows; `uids` per layer are
 * that layer's newest per_section. Everything else is counted, not listed. */
#ifndef JO_WORLD_DIGEST_H
#define JO_WORLD_DIGEST_H
#include "db.h"
#include <time.h>

/* `now` 0 = time(NULL). Sets *status; returns malloc'd JSON. */
char *world_digest(db_handle *db, const char *tenant, const char *qs,
                   time_t now, int *status);

#endif
