/* core/worldplaces.c — see worldplaces.h. (Placeholder bodies; the index
 * lands in the next commit. Every call answers "nothing indexed".) */
#include "worldplaces.h"
#include <stdlib.h>

int worldplaces_size(db_handle *db) { (void)db; return 0; }
int worldplaces_nearest(db_handle *db, double lat, double lon, double max_km,
                        worldplaces_hit *out) {
  (void)db; (void)lat; (void)lon; (void)max_km; (void)out; return 0; }
int worldplaces_search(db_handle *db, const char *q, int has_near,
                       double near_lat, double near_lon,
                       worldplaces_hit *out, int cap) {
  (void)db; (void)q; (void)has_near; (void)near_lat; (void)near_lon;
  (void)out; (void)cap; return 0; }
int worldplaces_geotag_text(db_handle *db, const char *text,
                            worldplaces_hit *out) {
  (void)db; (void)text; (void)out; return 0; }
char *worldplaces_country_info_json(db_handle *db, const char *iso2) {
  (void)db; (void)iso2; return NULL; }
void worldplaces_invalidate(void) {}
