/* cam_world_dir_centre_est.c — DIR Centre-Est national-road webcams (France).
 *
 * OSIRIS region 'france', DIR Centre-Est part (src/app/api/cctv/france.ts,
 * MIT). The operator's map page declares every camera inline:
 *
 *   var donneesCamera = [ {id: 4, latitude: 47.2979, longitude:2.95234,
 *     cap:60, secteur:2, description:"Pouilly-s/-Loire A77 PR117+280",
 *     direction:"vers Moulins"}, … ]
 *
 * (31 objects on 2026-12-09; one is a map sector framing with no
 * description, which is not a camera and is not emitted.) Each camera
 * uploads a 25-second clip every five minutes to
 * /streams/last/nce.<id>.mp4 (the URL OSIRIS used). `cap` (heading) and
 * `secteur` are kept.
 *
 * Each camera -> camera_upsert(..., "dir_centre_est"). */
#include "cam_world.inc"

#define DCE_ID   "cam-dir-centre-est"
#define DCE_BASE "https://www.webcams-dir.centre-est.developpement-durable.gouv.fr"

/* Read `key:` followed by a number or a "string" inside [obj, end). */
static int field(const char *obj, const char *end, const char *key,
                 char *out, size_t cap) {
  size_t kl = strlen(key);
  for (const char *p = obj; p && p < end; p++) {
    p = strstr(p, key);
    if (!p || p >= end) return 0;
    char prev = p > obj ? p[-1] : '{';
    const char *q = p + kl;
    while (q < end && (*q == ' ' || *q == '\t')) q++;
    if ((prev == '{' || prev == ',' || prev == ' ' || prev == '\t' ||
         prev == '\n' || prev == '\r') && q < end && *q == ':') {
      q++;
      while (q < end && (*q == ' ' || *q == '\t')) q++;
      size_t n = 0;
      if (*q == '"') {
        q++;
        while (q < end && *q != '"' && n + 1 < cap) out[n++] = *q++;
      } else {
        while (q < end && *q != ',' && *q != '}' && *q != ' ' && n + 1 < cap) out[n++] = *q++;
      }
      out[n] = 0;
      return 1;
    }
  }
  return 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  char *html = feed_get_text(ctx->http, DCE_BASE "/", 30000);
  if (!html) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] fetch failed: %s\n", DCE_ID, st);
    return -1;
  }
  int n = 0, objs = 0; long nogeo = 0;
  for (const char *p = html; (p = strstr(p, "{id:")) != NULL; ) {
    const char *end = strchr(p, '}');
    if (!end) break;
    char id[16], la[32], lo[32], desc[256], dir[128], cap[16], sec[16];
    if (!field(p, end, "latitude", la, sizeof la)) { p = end; continue; }
    objs++;
    field(p, end, "id", id, sizeof id);
    field(p, end, "longitude", lo, sizeof lo);
    if (!field(p, end, "description", desc, sizeof desc) || !desc[0]) {
      p = end; continue;           /* a map sector framing, not a camera */
    }
    if (!field(p, end, "direction", dir, sizeof dir)) dir[0] = 0;
    if (!field(p, end, "cap", cap, sizeof cap)) cap[0] = 0;
    if (!field(p, end, "secteur", sec, sizeof sec)) sec[0] = 0;
    double lat = strtod(la, NULL), lon = strtod(lo, NULL);
    if (!camw_geo_ok(lat, lon)) { nogeo++; p = end; continue; }
    char name[400], strm[200];
    if (dir[0]) snprintf(name, sizeof name, "%s (%s)", desc, dir);
    else snprintf(name, sizeof name, "%s", desc);
    snprintf(strm, sizeof strm, "%s/streams/last/nce.%s.mp4", DCE_BASE, id);
    cam_kv more[5] = {
      { .k = "description", .sv = desc },
      { .k = "direction", .sv = dir[0] ? dir : NULL },
      { .k = "heading", .sv = cap[0] ? cap : NULL },
      { .k = "sector", .sv = sec[0] ? sec : NULL },
      { .k = "stream_type", .sv = "mp4" },
    };
    camw_cam c = {
      .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
      .country = "FR", .url = NULL, .stream_url = strm,
      .operator_ = "DIR Centre-Est", .region = "france", .camera_id = id,
      .geo_provenance = "operator-published", .geo_precision = "exact",
      .more = more, .nmore = 5,
    };
    if (camw_upsert(ctx, sink, "dir_centre_est", &c) >= 0) n++;
    p = end;
  }
  free(html);
  if (objs == 0) {
    fprintf(stderr, "[%s] the page carried no camera array — not the map "
                    "page; reporting a failed fetch\n", DCE_ID);
    return -1;
  }
  camw_skipped(sink, DCE_ID, DCE_BASE, n, nogeo, "cameras without a usable position");
  fprintf(stderr, "[%s] upserted %d cameras\n", DCE_ID, n);
  return 0;
}

static const source_def cam_world_dir_centre_est_def = {
  .id = DCE_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: DIR Centre-Est national-road webcams (France)",
  .layer = "cameras", .category = "infrastructure", .type = "scraped",
  .update_interval_sec = 3600, .run = run,
  .url = DCE_BASE "/",
  .description = "DIR Centre-Est webcams on the national roads around Lyon, "
                 "Saint-Étienne and Grenoble: per-camera position, PR "
                 "description, direction, heading and the latest-clip URL.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_dir_centre_est_def)
