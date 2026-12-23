/* collectors/transport/sources/jartic_traffic.c
 * JARTIC traffic-jam forecasts (general roads), live JSON at
 * https://www.jartic.or.jp/d/service/trafficjam/general.json.
 *
 * The old row_traffic.json URL answered 404 and the previous port discarded
 * the body even on 200. JARTIC's trafficjam/general.json is live and returns
 * updateDate plus per-region arrays of destinations/start points and
 * routeDetailList forecasts (time window, peak length/time, normal vs
 * congested travel time, detour and cause). Every entry's routeDetailList is
 * emitted with the full nested detail preserved in properties_json. */
#include "source.h"
#include "lib/feedlib.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JARTIC_FORECAST_URL \
  "https://www.jartic.or.jp/d/service/trafficjam/general.json"

static const char *sv(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  return (v && cJSON_IsString(v) && v->valuestring && v->valuestring[0])
           ? v->valuestring : NULL;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  cJSON *root = feed_get_json(ctx->http, JARTIC_FORECAST_URL, 30000);
  if (!root || !cJSON_IsObject(root)) {
    if (root) cJSON_Delete(root);
    fprintf(stderr, "[jartic-traffic] %s did not answer with JSON\n",
            JARTIC_FORECAST_URL);
    return -1;
  }

  const char *update = sv(root, "updateDate");
  int emitted = 0, regions = 0;

  const cJSON *reg;
  cJSON_ArrayForEach(reg, root) {
    if (!reg->string || strcmp(reg->string, "updateDate") == 0) continue;
    if (!cJSON_IsArray(reg)) continue;
    regions++;
    int ei = 0;
    const cJSON *entry;
    cJSON_ArrayForEach(entry, reg) {
      const char *dest = sv(entry, "destination");
      const char *start = sv(entry, "startPoint");
      const char *days = sv(entry, "targetDays");
      const cJSON *details = cJSON_GetObjectItem(entry, "routeDetailList");
      int di = 0;
      if (cJSON_IsArray(details)) {
        const cJSON *det;
        cJSON_ArrayForEach(det, details) {
          const char *route = sv(det, "routeName");
          const char *dir = sv(det, "direction");
          const char *tz = sv(det, "timeZone");
          const char *peak = sv(det, "peakTime");
          const char *len = sv(det, "peakLength");
          const char *cause = sv(det, "comment");

          char key[96];
          snprintf(key, sizeof key, "%s|%d|%d", reg->string, ei, di);

          cJSON *p = cJSON_CreateObject();
          cJSON_AddStringToObject(p, "region", reg->string);
          if (update) cJSON_AddStringToObject(p, "updateDate", update);
          if (dest) cJSON_AddStringToObject(p, "destination", dest);
          if (start) cJSON_AddStringToObject(p, "startPoint", start);
          if (days) cJSON_AddStringToObject(p, "targetDays", days);
          cJSON_AddItemToObject(p, "detail", cJSON_Duplicate(det, 1));
          cJSON_AddItemToObject(p, "entry", cJSON_Duplicate(entry, 1));
          char *pj = cJSON_PrintUnformatted(p);

          char title[512];
          snprintf(title, sizeof title, "%s%s%s%s%s%s%s%s%s",
                   dest ? dest : "JARTIC forecast",
                   route ? " — " : "", route ? route : "",
                   tz ? " " : "", tz ? tz : "",
                   peak ? " peak " : "", peak ? peak : "",
                   len ? " " : "", len ? len : "");

          char summary[512];
          snprintf(summary, sizeof summary, "%s%s%s%s%s%s%s",
                   start ? start : "",
                   days ? "; " : "", days ? days : "",
                   dir ? "; " : "", dir ? dir : "",
                   cause ? "; " : "", cause ? cause : "");

          intel_item it = {0};
          it.remote_key      = key;
          it.title           = title;
          it.summary         = summary;
          it.link            = JARTIC_FORECAST_URL;
          it.lang            = "ja";
          it.record_type     = "traffic-congestion-forecast";
          it.properties_json = pj ? pj : "{}";
          it.tags_json       = "[\"transport\",\"traffic\",\"jartic\",\"forecast\"]";
          if (sink->emit(sink, &it) >= 0) emitted++;

          free(pj);
          cJSON_Delete(p);
          di++;
        }
      } else if (dest || start) {
        char key[96];
        snprintf(key, sizeof key, "%s|%d|entry", reg->string, ei);
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "region", reg->string);
        if (update) cJSON_AddStringToObject(p, "updateDate", update);
        cJSON_AddItemToObject(p, "entry", cJSON_Duplicate(entry, 1));
        char *pj = cJSON_PrintUnformatted(p);
        intel_item it = {0};
        it.remote_key      = key;
        it.title           = dest ? dest : (start ? start : "JARTIC forecast");
        it.summary         = days ? days : start;
        it.link            = JARTIC_FORECAST_URL;
        it.lang            = "ja";
        it.record_type     = "traffic-congestion-forecast";
        it.properties_json = pj ? pj : "{}";
        it.tags_json       = "[\"transport\",\"traffic\",\"jartic\",\"forecast\"]";
        if (sink->emit(sink, &it) >= 0) emitted++;
        free(pj);
        cJSON_Delete(p);
      }
      ei++;
    }
  }

  cJSON_Delete(root);
  if (regions == 0) {
    fprintf(stderr, "[jartic-traffic] no region arrays in response\n");
    return -1;
  }
  fprintf(stderr, "[jartic-traffic] emitted %d across %d region(s)\n",
          emitted, regions);
  return 0;
}

static const source_def jartic_traffic_def = {
  .id = "jartic-traffic", .collector = "transport",
  .name = "JARTIC Traffic", .name_ja = "JARTIC 道路交通情報",
  .url = JARTIC_FORECAST_URL,
  .update_interval_sec = 3600, .run = run,
};
REGISTER_SOURCE(jartic_traffic_def)
