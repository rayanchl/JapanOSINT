/* core/worldapi.h — /api/world/{places,sanctions,dossier} (OSIRIS places,
 * sanctions and region dossier, ported). Every route answers from what the
 * engine stores (the GeoNames index, intel_items) or from one named upstream
 * (Wikidata, OSRM/Valhalla, OpenSanctions); nothing is invented, and an
 * upstream that did not answer is said to have not answered.
 *
 *   GET /api/world/places/nearest?lat=&lon=[&max_km=50]
 *   GET /api/world/places/search?q=[&near=lat,lon][&limit=8]
 *   GET /api/world/places/country?code=JP
 *   GET /api/world/places/directions?from=lat,lon&to=lat,lon[&mode=car|foot|bike]
 *   GET /api/world/sanctions?q=[&schema=][&limit=25]
 *   GET /api/world/sanctions/crosscheck[?names=a,b][&minScore=0.92]
 *                                      [&sources=vessels,edinet,names][&days=7]
 *   GET /api/world/dossier?lat=&lon=[&radius_km=50][&per_section=5]
 *   GET /api/world/dossier/jma-quake?eid=|at=[&lat=&lon=]
 *
 * Shapes are documented above each handler in worldapi.c. */
#ifndef JO_WORLDAPI_H
#define JO_WORLDAPI_H
#include "db.h"

/* A semsearch_route_fn: `id` is the path after "/api/world" (e.g.
 * "/places/nearest"), `qs` the raw query string. Runs off the event loop. */
char *worldapi_route(db_handle *db, const char *tenant, const char *id,
                     const char *qs, int is_operator, int *status);

#endif
