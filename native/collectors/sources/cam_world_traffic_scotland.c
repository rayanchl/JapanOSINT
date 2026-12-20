/* cam_world_traffic_scotland.c — Traffic Scotland trunk-road cameras.
 *
 * OSIRIS region 'scotland' (src/app/api/cctv/scotland.ts, MIT): Transport
 * Scotland's traveller site publishes its camera index as keyless JSON at
 * https://www.traffic.gov.scot/tsis/cameras — {"status":"ok","results":[…]},
 * one object per site with sid, title, lat, lng, roadname, images and region.
 * The picture of a site is served as an HTML fragment with the JPEG inlined
 * (base64) at /tsis/camerahtml?sid=<sid>; that fragment is the camera's own
 * page here (`url`), and is what core/cameraproxy.c / the viewer open.
 *
 * Differences from OSIRIS (rule 2): OSIRIS dropped sites outside a Scotland
 * box and, every six hours, fetched every site's picture and hid the ones
 * showing the "camera unavailable" stand-in. Here every site with a position
 * is emitted; availability of a frame is the viewer's concern, not a reason
 * to drop a registered camera.
 *
 * Each site -> camera_upsert(..., "traffic_scotland"). */
#include "cam_world.inc"

#define TS_URL "https://www.traffic.gov.scot/tsis/cameras"
#define TS_ID  "cam-traffic-scotland"

static double num_or_str(cJSON *o, const char *k) {
  cJSON *v = cJSON_GetObjectItem(o, k);
  if (cJSON_IsNumber(v)) return v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring[0]) {
    char *end; double d = strtod(v->valuestring, &end);
    if (end != v->valuestring) return d;
  }
  return NAN;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *hdrs[] = { "Accept: application/json", NULL };
  cJSON *doc = feed_get_json_h(ctx->http, TS_URL, hdrs, 30000);
  cJSON *res = doc ? cJSON_GetObjectItem(doc, "results") : NULL;
  if (!cJSON_IsArray(res)) {
    char st[96];
    if (doc) snprintf(st, sizeof st, "an answer with no results array");
    else camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] fetch failed: %s\n", TS_ID, st);
    cJSON_Delete(doc);
    return -1;
  }
  int n = 0; long nogeo = 0;
  cJSON *s;
  cJSON_ArrayForEach(s, res) {
    double lat = num_or_str(s, "lat"), lon = num_or_str(s, "lng");
    if (!camw_geo_ok(lat, lon)) { nogeo++; continue; }
    char sid[32]; sid[0] = 0;
    cJSON *sv = cJSON_GetObjectItem(s, "sid");
    if (cJSON_IsString(sv)) snprintf(sid, sizeof sid, "%s", sv->valuestring);
    else if (cJSON_IsNumber(sv)) snprintf(sid, sizeof sid, "%.0f", sv->valuedouble);
    const char *title = jo_sv(s, "title");
    char name[256];
    if (title && *title) snprintf(name, sizeof name, "%s", title);
    else snprintf(name, sizeof name, "Traffic Scotland camera %s", sid);
    char page[160]; page[0] = 0;
    if (sid[0])
      snprintf(page, sizeof page,
               "https://www.traffic.gov.scot/tsis/camerahtml?sid=%s", sid);
    cam_kv more[3] = {
      { .k = "roadname", .sv = jo_sv(s, "roadname") },
      { .k = "images", .sv = jo_sv(s, "images") },
      { .k = "traffic_region", .sv = jo_sv(s, "region") },
    };
    camw_cam c = {
      .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
      .country = "GB",
      .url = page[0] ? page : NULL,
      .operator_ = "Transport Scotland (Traffic Scotland)",
      .region = "scotland", .camera_id = sid,
      .geo_provenance = "operator-published", .geo_precision = "exact",
      .more = more, .nmore = 3,
    };
    if (camw_upsert(ctx, sink, "traffic_scotland", &c) >= 0) n++;
  }
  camw_skipped(sink, TS_ID, TS_URL, n, nogeo,
               "sites the index lists without a latitude/longitude");
  cJSON_Delete(doc);
  fprintf(stderr, "[%s] upserted %d cameras (%ld without position)\n", TS_ID,
          n, nogeo);
  return 0;
}

static const source_def cam_world_traffic_scotland_def = {
  .id = TS_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: Traffic Scotland trunk-road cameras",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 3600, .run = run,
  .url = TS_URL,
  .description = "Transport Scotland's trunk-road camera sites: per-site "
                 "coordinates, title, road, traffic region and the page that "
                 "serves the current picture.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_traffic_scotland_def)
