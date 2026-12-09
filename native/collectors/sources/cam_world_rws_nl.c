/* cam_world_rws_nl.c — Rijkswaterstaat motorway cameras (Netherlands).
 *
 * OSIRIS regions 'netherlands' and the Rijkswaterstaat half of 'europe'
 * (src/app/api/cctv/netherlands.ts, MIT): the operator's own camera index
 * behind rwsverkeersinfo.nl, keyless JSON, one object per camera with its
 * own latitude/longitude, road, nearby place, a still (`static_url`) and an
 * embeddable live stream (`stream_url`, operated by INMOVES).
 *
 * Endpoint: https://api.rwsverkeersinfo.nl/api/cameras/ — the bare
 * /api/cameras answers 301 to the trailing-slash form (measured 2026-12-09),
 * so the collector asks for the form that answers.
 *
 * Differences from OSIRIS, both rule 2 (never discard): OSIRIS dropped any
 * camera outside a Netherlands bounding box and any with neither a still nor
 * a stream; here every camera with a position is emitted, and a camera
 * without one is counted in-band (camw_skipped). The stills are
 * hotlink-protected (stream.inmoves.nl answers 401 without a Referer) — that
 * is a viewer concern for core/cameraproxy.c, not a reason to drop the row.
 *
 * Each camera -> camera_upsert(..., "rws_nl"). */
#include "cam_world.inc"

#define RWS_URL "https://api.rwsverkeersinfo.nl/api/cameras/"
#define RWS_ID  "cam-rws-nl"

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
  cJSON *doc = feed_get_json(ctx->http, RWS_URL, 30000);
  if (!cJSON_IsArray(doc)) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] fetch failed: %s\n", RWS_ID, st);
    cJSON_Delete(doc);
    return -1;
  }
  int n = 0; long nogeo = 0;
  cJSON *cam;
  cJSON_ArrayForEach(cam, doc) {
    double lat = num_or_str(cam, "latitude"), lon = num_or_str(cam, "longitude");
    if (!camw_geo_ok(lat, lon)) { nogeo++; continue; }
    char idb[32]; idb[0] = 0;
    cJSON *idv = cJSON_GetObjectItem(cam, "id");
    if (cJSON_IsNumber(idv)) snprintf(idb, sizeof idb, "%.0f", idv->valuedouble);
    else if (cJSON_IsString(idv)) snprintf(idb, sizeof idb, "%s", idv->valuestring);
    const char *road = jo_sv(cam, "road"), *near = jo_sv(cam, "near");
    const char *locd = jo_sv(cam, "location_description");
    char name[256];
    if (road && *road && near && *near) snprintf(name, sizeof name, "%s — %s", road, near);
    else if (road && *road) snprintf(name, sizeof name, "%s", road);
    else if (near && *near) snprintf(name, sizeof name, "%s", near);
    else if (locd && *locd) snprintf(name, sizeof name, "%s", locd);
    else snprintf(name, sizeof name, "RWS camera %s", idb);
    cam_kv more[5] = {
      { .k = "road", .sv = road },
      { .k = "near", .sv = near },
      { .k = "location_description", .sv = locd },
      { .k = "description", .sv = jo_sv(cam, "description") },
      { .k = "attribution", .sv = jo_sv(cam, "attribution") },
    };
    const char *still = jo_sv(cam, "static_url"), *stream = jo_sv(cam, "stream_url");
    camw_cam c = {
      .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
      .country = "NL",
      .url = stream ? stream : still,
      .image_url = still, .stream_url = stream,
      .operator_ = "Rijkswaterstaat", .region = "netherlands", .camera_id = idb,
      .geo_provenance = "operator-published", .geo_precision = "exact",
      .more = more, .nmore = 5,
    };
    if (camw_upsert(ctx, sink, "rws_nl", &c) >= 0) n++;
  }
  camw_skipped(sink, RWS_ID, RWS_URL, n, nogeo,
               "cameras the index lists without a latitude/longitude");
  cJSON_Delete(doc);
  fprintf(stderr, "[%s] upserted %d cameras (%ld without position)\n", RWS_ID,
          n, nogeo);
  return 0;
}

static const source_def cam_world_rws_nl_def = {
  .id = RWS_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: Rijkswaterstaat motorway cameras (NL)",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 1800, .run = run,
  .url = RWS_URL,
  .description = "Rijkswaterstaat's operator-controlled HD motorway cameras: "
                 "per-camera coordinates, road, nearby place, still image and "
                 "live stream URL.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_rws_nl_def)
