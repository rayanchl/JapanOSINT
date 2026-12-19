/* collectors/infrastructure/sources/cell_towers.c
 * Port of server/src/collectors/cellTowers.js.
 * The primary tryOpenCellID() path needs OPENCELLID_KEY (no faithful keyless
 * live path). The faithful keyless live path the JS actually runs is
 * tryOSMCommTowers() — a fetchOverpassTiled sweep of OSM comm-tower tagging.
 * The curated MIC_STATIONS / RAKUTEN_TOWERS / generateSeedData() synthetic
 * arrays are NOT ported (HARD RULE 7 — offline seed). Properties built in
 * EXACT JS key order (featureUid parity). */
#include "lib/geojson.h"
#include "source.h"
#include "lib/overpass.h"
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static void body(const char *b, char *o, size_t n, void *ud) {
  snprintf(o, n,
    "node[\"tower:type\"=\"communication\"](%s);"
    "way[\"tower:type\"=\"communication\"](%s);"
    "node[\"man_made\"=\"mast\"][\"tower:type\"~\"communication|cellular\"](%s);"
    "way[\"man_made\"=\"mast\"][\"tower:type\"~\"communication|cellular\"](%s);"
    "node[\"man_made\"=\"communications_tower\"](%s);"
    "way[\"man_made\"=\"communications_tower\"](%s);"
    "node[\"communication:mobile_phone\"=\"yes\"](%s);"
    "way[\"communication:mobile_phone\"=\"yes\"](%s);",
    b, b, b, b, b, b, b, b);
}

static cJSON *map(cJSON *el, int i, double lon, double lat, void *ud) {
  cJSON *f = gj_point_feature(lon, lat);

  cJSON *p = cJSON_CreateObject();
  cJSON *etype = cJSON_GetObjectItem(el, "type");
  cJSON *eid = cJSON_GetObjectItem(el, "id");
  const char *ets = (etype && cJSON_IsString(etype)) ? etype->valuestring : "";
  long long eidv = (eid && cJSON_IsNumber(eid)) ? (long long)eid->valuedouble : 0;
  char idbuf[96];
  snprintf(idbuf, sizeof idbuf, "OSM_%s_%lld", ets, eidv);
  cJSON_AddStringToObject(p, "tower_id", idbuf);

  /* no-fabrication (house rule 1): an untagged tower used to be labelled
   * "Comm tower <loop index>" — an invented name, and one that changed with
   * Overpass's element order. Absent stays null. */
  const char *name = ov_tag(el, "name");
  if (name) cJSON_AddStringToObject(p, "name", name);
  else cJSON_AddItemToObject(p, "name", cJSON_CreateNull());
  const char *oper = ov_tag(el, "operator");
  if (oper) cJSON_AddStringToObject(p, "operator", oper);
  else cJSON_AddItemToObject(p, "operator", cJSON_CreateNull());
  const char *opshort = ov_tag(el, "operator:short");
  const char *carrier = oper ? oper : opshort;
  if (carrier) cJSON_AddStringToObject(p, "carrier", carrier);
  else cJSON_AddItemToObject(p, "carrier", cJSON_CreateNull());
  const char *tt = ov_tag(el, "tower:type");
  if (!tt) tt = ov_tag(el, "man_made");
  if (tt) cJSON_AddStringToObject(p, "tower_type", tt);
  else cJSON_AddItemToObject(p, "tower_type", cJSON_CreateNull());
  /* OSM `height` is free text ("45", "45 m", "approx. 30", "unknown").
   * atof() read every non-number as 0 m. A number counts only when the whole
   * tag is a number with an optional metre unit; anything else stays as the
   * text the mapper wrote (height_raw) and height_m is null. */
  const char *h = ov_tag(el, "height");
  double hm = 0;
  int hok = 0;
  if (h) {
    char *end = NULL;
    hm = strtod(h, &end);
    if (end && end != h) {
      while (*end == ' ') end++;
      if (*end == 'm' && (end[1] == 0 || end[1] == ' ')) end++;
      while (*end == ' ') end++;
      hok = (*end == 0) && isfinite(hm);
    }
  }
  cJSON_AddItemToObject(p, "height_m",
                        hok ? cJSON_CreateNumber(hm) : cJSON_CreateNull());
  if (h && !hok) cJSON_AddStringToObject(p, "height_raw", h);
  const char *mp = ov_tag(el, "communication:mobile_phone");
  cJSON_AddStringToObject(p, "radio",
                          (mp && strcmp(mp, "yes") == 0) ? "mobile"
                                                         : "communication");
  cJSON_AddStringToObject(p, "country", "JP");
  cJSON_AddStringToObject(p, "source", "osm_overpass");
  cJSON_AddItemToObject(f, "properties", p);
  return f;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int n = overpass_tiled_collect(ctx, sink, body, 180, 90000, map, NULL);
  return n >= 0 ? 0 : -1;
}

static const source_def cell_towers_def = {
  .id = "cell-towers", .collector = "infrastructure",
  .name = "Cell Towers", .name_ja = "携帯基地局",
   .update_interval_sec = 86400, .run = run };
REGISTER_SOURCE(cell_towers_def)
