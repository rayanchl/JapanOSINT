/* cam_world_autostrade_it.c — Autostrade per l'Italia motorway cameras.
 *
 * OSIRIS region 'italy', motorway half (src/app/api/cctv/italy.ts, MIT): the
 * list Autostrade's own traffic map loads (https://www.autostrade.it/it/webcam),
 * keyless JSON {"webcams":[…]}, one object per camera with its own
 * n_crd_lat/n_crd_lon, road (t_des_str), place (t_des), kilometre point and
 * the clip it last recorded. Each camera is a short MP4 re-recorded every few
 * minutes and overwritten at the same address, joined onto Autostrade's video
 * host (measured 2026-12-09: video-mp4_hq/<frames.V.t_url> answers 206
 * video/mp4; 983 cameras listed).
 *
 * Differences from OSIRIS (rule 2): OSIRIS dropped cameras outside an Italy
 * box, cameras whose clip path did not match its expected shape, and cameras
 * whose last clip was over a day old. Here every camera with a position is
 * emitted; the clip's day/time travels with it (`clip_day`, `clip_time`) so a
 * consumer can see a camera that has stopped recording, and a clip path of an
 * unexpected shape is carried as `clip_path` without being joined into a URL.
 *
 * Each camera -> camera_upsert(..., "autostrade_it"). */
#include "cam_world.inc"
#include <ctype.h>

#define ASPI_URL   "https://viabilita.autostrade.it/json/webcams.json"
#define ASPI_VIDEO "https://video.autostrade.it/video-mp4_hq/"
#define ASPI_ID    "cam-autostrade-it"

/* The one shape a clip path takes: "dt4/<uuid>-<n>.mp4" (OSIRIS CLIP_PATH). */
static int clip_ok(const char *s) {
  if (!s) return 0;
  const char *sl = strchr(s, '/');
  if (!sl || sl - s < 2 || sl - s > 8) return 0;
  for (const char *p = s; p < sl; p++)
    if (!(islower((unsigned char)*p) || isdigit((unsigned char)*p))) return 0;
  size_t L = strlen(sl + 1);
  if (L < 41 || strcmp(sl + 1 + L - 4, ".mp4") != 0) return 0;
  for (const char *p = sl + 1; *p; p++)
    if (!(isxdigit((unsigned char)*p) || *p == '-' || *p == '.' ||
          isalpha((unsigned char)*p) || isdigit((unsigned char)*p)))
      return 0;
  return strstr(sl + 1, "..") == NULL;
}

static double num(cJSON *o, const char *k) {
  cJSON *v = cJSON_GetObjectItem(o, k);
  if (cJSON_IsNumber(v)) return v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring[0]) return strtod(v->valuestring, NULL);
  return NAN;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  cJSON *doc = feed_get_json(ctx->http, ASPI_URL, 60000);
  cJSON *list = doc ? cJSON_GetObjectItem(doc, "webcams") : NULL;
  if (!cJSON_IsArray(list)) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] fetch failed or no webcams[]: %s\n", ASPI_ID, st);
    cJSON_Delete(doc);
    return -1;
  }
  int n = 0; long nogeo = 0;
  cJSON *c;
  cJSON_ArrayForEach(c, list) {
    double lat = num(c, "n_crd_lat"), lon = num(c, "n_crd_lon");
    if (!camw_geo_ok(lat, lon)) { nogeo++; continue; }
    char idb[32], kmb[32];
    double tel = num(c, "c_tel");
    snprintf(idb, sizeof idb, "%.0f", isfinite(tel) ? tel : 0);
    double km = num(c, "n_prg_km");
    if (isfinite(km)) snprintf(kmb, sizeof kmb, "%.1f", km); else kmb[0] = 0;
    const char *road = jo_sv(c, "t_des_str"), *where = jo_sv(c, "t_des");
    const char *pub = jo_sv(c, "t_des_pub");
    char name[320];
    if (pub && *pub) snprintf(name, sizeof name, "%s", pub);
    else if (road && where) snprintf(name, sizeof name, "%s %s", road, where);
    else snprintf(name, sizeof name, "Autostrade camera %s", idb);
    cJSON *frames = cJSON_GetObjectItem(c, "frames");
    cJSON *fv = frames ? cJSON_GetObjectItem(frames, "V") : NULL;
    const char *clip = fv ? jo_sv(fv, "t_url") : NULL;
    char stream[512]; stream[0] = 0;
    if (clip_ok(clip)) snprintf(stream, sizeof stream, "%s%s", ASPI_VIDEO, clip);
    cam_kv more[8] = {
      { .k = "road", .sv = road },
      { .k = "road_code", .sv = jo_sv(c, "c_str") },
      { .k = "place", .sv = where },
      { .k = "km", .sv = kmb[0] ? kmb : NULL },
      { .k = "direction", .sv = jo_sv(c, "c_ver_per") },
      { .k = "clip_day", .sv = jo_sv(c, "t_day") },
      { .k = "clip_time", .sv = jo_sv(c, "t_time") },
      { .k = "clip_path", .sv = clip },
    };
    camw_cam cam = {
      .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
      .country = "IT", .stream_url = stream[0] ? stream : NULL,
      .operator_ = "Autostrade per l'Italia", .region = "italy",
      .camera_id = idb, .geo_provenance = "operator-published",
      .geo_precision = "exact", .more = more, .nmore = 8,
    };
    if (camw_upsert(ctx, sink, "autostrade_it", &cam) >= 0) n++;
  }
  camw_skipped(sink, ASPI_ID, ASPI_URL, n, nogeo,
               "cameras the list carries without n_crd_lat/n_crd_lon");
  cJSON_Delete(doc);
  fprintf(stderr, "[%s] upserted %d cameras (%ld without position)\n",
          ASPI_ID, n, nogeo);
  return 0;
}

static const source_def cam_world_autostrade_it_def = {
  .id = ASPI_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: Autostrade per l'Italia motorway cameras",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 1800, .run = run,
  .url = ASPI_URL,
  .description = "Every camera on Autostrade per l'Italia's motorways from "
                 "the list its traffic map loads: per-camera coordinates, "
                 "road, kilometre point and the latest MP4 clip.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_autostrade_it_def)
