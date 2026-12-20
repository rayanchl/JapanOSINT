/* core/worldmobapi.h — /api/world/{aviation,cameras}/... on-demand lookups.
 *
 * Ported from OSIRIS src/app/api/{aircraft,aircraft/live,flight-route,cctv/resolve}
 * via the stale Node port server/src/world/aviation/lookup.js and cameras/ (router, details, handlers)
 * (MIT, docs/osiris/). The response contracts are the ones the map's aircraft
 * card and camera viewer were written against:
 *
 *   GET /api/world/aviation/live?hex=      {hex,lat,lon,alt_ft,gs_kt,track,callsign,
 *                                           on_ground,seen_s,source}; 404 no position
 *   GET /api/world/aviation/aircraft?hex=  {hex,registration,type_code,manufacturer,
 *                                           model,owner,country,photo_url,source}; 404
 *   GET /api/world/aviation/route?callsign={callsign,origin,destination,source}
 *                                           (origin/destination null when unknown)
 *   GET /api/world/cameras/details?ids=a,b {cameras:{id:props}} from the camera
 *                                           store (intel_items), ≤200 ids
 *   GET /api/world/cameras/resolve?url=    {embeddable,kind[,videoId,embedUrl]}
 *
 * An unknown field is JSON null, never a guess. Upstream lookups are cached in
 * process (live 5 s, airframe 6 h / miss 10 min, route 30 min / miss 2 min,
 * resolve 10 min / unreachable 30 s) so a card re-opening does not re-ask. */
#ifndef JO_WORLDMOBAPI_H
#define JO_WORLDMOBAPI_H
#include "db.h"

/* Network-bound routes (run off the event loop). `what` is "live",
 * "aircraft", "route" or "resolve"; `arg` the hex / callsign / url.
 * Returns malloc'd JSON; *status set. */
char *worldmob_lookup(const char *what, const char *arg, int *status);

/* DB-only: camera details for a comma-separated id list (intel uid, or a
 * camera_uid, which is looked up as "camera-discovery|<camera_uid>"). */
char *worldmob_camera_details(db_handle *db, const char *ids_csv, int *status);

#endif
