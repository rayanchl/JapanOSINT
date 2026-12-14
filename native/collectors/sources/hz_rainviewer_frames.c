/* collectors/sources/hz_rainviewer_frames.c
 * RainViewer global precipitation-radar composite — the FRAME INDEX.
 *
 * Endpoint (keyless): https://api.rainviewer.com/public/weather-maps.json
 *   { version, generated, host:"https://tilecache.rainviewer.com",
 *     radar:{ past:[{time,path}], nowcast:[{time,path}] },
 *     satellite:{ infrared:[{time,path}] } }
 * Measured 2026-12-09: 13 past radar frames (10-minute steps, last ~2 h),
 * nowcast and infrared empty (RainViewer retired them from the free API).
 *
 * WHAT IS STORED. A raster product is tiles, not records: the records are the
 * FRAMES the upstream publishes, one per (product, time), each carrying the
 * XYZ tile template a map client draws it with:
 *   {host}{path}/256/{z}/{x}/{y}/2/1_1.png   (colour scheme 2, smoothed,
 *                                            snow shown — RainViewer's
 *                                            documented default rendering)
 * plus the raw path, epoch, ISO time and the product. Every frame of every
 * array is emitted (rule 2); an array RainViewer leaves empty emits nothing.
 *
 * GEOMETRY: none (has_geo=0), the same choice the tree made for the other
 * frame indexes (himawari-realtime, the JMA nowcast targetTimes rows): a
 * radar frame is a raster of the whole globe, not a place, and a frame row
 * must not stand in the point layers. The map draws the tiles directly.
 *
 * Frames expire upstream after ~2 h (the tile URL then 404s); the row keeps
 * the history of what was published and when, which is what a record is for.
 *
 * Licence: RainViewer public API, free with attribution "RainViewer". */
#include "lib/jocore.h"
#include "source.h"
#include "lib/feedlib.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define RV_URL "https://api.rainviewer.com/public/weather-maps.json"
#define RV_ID  "rainviewer-radar-frames"

static int rv_emit(intel_sink *sink, const char *host, const char *product,
                   cJSON *arr, double generated) {
  int n = 0;
  cJSON *f;
  cJSON_ArrayForEach(f, arr) {
    cJSON *t = cJSON_GetObjectItem(f, "time");
    const char *path = jo_sv(f, "path");
    if (!cJSON_IsNumber(t) || !path || path[0] != '/') continue;
    char iso[40] = {0};
    jo_iso_fmt((time_t)t->valuedouble, 0, iso, sizeof iso);
    char tiles[512];
    snprintf(tiles, sizeof tiles, "%s%s/256/{z}/{x}/{y}/2/1_1.png", host, path);

    cJSON *p = cJSON_Duplicate(f, 1);
    cJSON_AddStringToObject(p, "product", product);
    cJSON_AddStringToObject(p, "tile_url", tiles);
    cJSON_AddStringToObject(p, "host", host);
    if (iso[0]) cJSON_AddStringToObject(p, "frame_time", iso);
    if (generated > 0) cJSON_AddNumberToObject(p, "index_generated", generated);
    cJSON_AddStringToObject(p, "attribution", "RainViewer");
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);

    char title[160], key[256];
    snprintf(title, sizeof title, "RainViewer %s frame %s", product, iso[0] ? iso : path);
    snprintf(key, sizeof key, "%s|%.0f|%s", product, t->valuedouble, path);
    intel_item it = {0};
    it.remote_key      = key;
    it.title           = title;
    it.link            = "https://www.rainviewer.com/";
    it.lang            = "en";
    it.published_at    = iso[0] ? iso : NULL;
    it.record_type     = "radar-frame";
    it.properties_json = pj;
    it.tags_json       = "[\"weather\",\"radar\",\"precipitation\",\"raster\",\"rainviewer\"]";
    if (sink->emit(sink, &it) >= 0) n++;
    free(pj);
  }
  return n;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  cJSON *doc = feed_get_json(ctx->http, RV_URL, 20000);
  if (!doc) { fprintf(stderr, "[" RV_ID "] fetch/parse failed\n"); return -1; }
  const char *host = jo_sv(doc, "host");
  cJSON *radar = cJSON_GetObjectItem(doc, "radar");
  if (!host || strncmp(host, "https://", 8) != 0 || !cJSON_IsObject(radar)) {
    fprintf(stderr, "[" RV_ID "] not a weather-maps index\n");
    cJSON_Delete(doc);
    return -1;
  }
  cJSON *gen = cJSON_GetObjectItem(doc, "generated");
  double g = cJSON_IsNumber(gen) ? gen->valuedouble : 0;
  int n = 0;
  n += rv_emit(sink, host, "radar-past", cJSON_GetObjectItem(radar, "past"), g);
  n += rv_emit(sink, host, "radar-nowcast", cJSON_GetObjectItem(radar, "nowcast"), g);
  cJSON *sat = cJSON_GetObjectItem(doc, "satellite");
  if (cJSON_IsObject(sat))
    n += rv_emit(sink, host, "satellite-infrared", cJSON_GetObjectItem(sat, "infrared"), g);
  cJSON_Delete(doc);
  fprintf(stderr, "[" RV_ID "] emitted %d frames\n", n);
  return 0;
}

static const source_def hz_rainviewer_frames_def = {
  .id = RV_ID, .collector = "environment",
  .name = "RainViewer global radar frames",
  .update_interval_sec = 600, .run = run,
  .category = "weather", .type = "api", .url = RV_URL,
  .description = "Frame index of RainViewer's global precipitation-radar composite: every published "
                 "10-minute frame (time, path) with its XYZ tile template, for drawing the radar "
                 "loop on a map. Frames are rasters of the globe and carry no coordinates.",
  .license = "RainViewer public API — free with attribution \"RainViewer\".",
  .free_tier = 1,
};
REGISTER_SOURCE(hz_rainviewer_frames_def)
