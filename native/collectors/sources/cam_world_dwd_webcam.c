/* cam_world_dwd_webcam.c — Deutscher Wetterdienst weather webcams (Germany).
 *
 * OSIRIS region 'dwd' (src/app/api/cctv/dwd.ts, MIT). DWD publishes its
 * station webcams on the open-data server, one folder per camera:
 *   https://opendata.dwd.de/weather/webcam/<Station-Dir>/
 * each holding <Station-Dir>_latest_<size>.jpg plus the timestamped frames,
 * EXIF and camera-settings files. The run READS the directory listing, so the
 * set of cameras is the server's, not a list frozen in the code.
 *
 * The server publishes NO coordinates (the EXIF GPS block is empty — measured
 * 2026-12-09 on Hamburg-SO, Wasserkuppe-SW). The positions below are the ones
 * OSIRIS curated for each folder: the DWD observatory / station the camera
 * stands at. They are carried as geo_provenance "osiris-curated",
 * geo_precision "station", geo_uncertain — the point is the station, not a
 * measured camera position. A folder the listing names that has no curated
 * position cannot be drawn: it is counted in-band (camw_skipped), never
 * placed by guess.
 *
 * Each camera -> camera_upsert(..., "dwd_webcam"). */
#include "cam_world.inc"

#define DWD_BASE "https://opendata.dwd.de/weather/webcam/"
#define DWD_ID   "cam-dwd-webcam"

typedef struct { const char *dir; double lat, lon; const char *name; } dwd_pos;

static const dwd_pos POS[] = {
  {"Hamburg-SO", 53.547, 9.9672, "Hamburg, Port of Hamburg looking south-east"},
  {"Hamburg-SW", 53.547, 9.9672, "Hamburg, Port of Hamburg looking south-west"},
  {"Hohenpeissenberg-S", 47.8009, 11.0108, "Hohenpeißenberg Observatory looking south"},
  {"Lindenberg-NNE", 52.2085, 14.118, "Lindenberg Observatory looking north-north-east"},
  {"Offenbach-O", 50.103, 8.7465, "Offenbach, DWD headquarters looking east"},
  {"Offenbach-W", 50.103, 8.7465, "Offenbach, DWD headquarters looking west"},
  {"Schmuecke-SW", 50.6545, 10.7696, "Schmücke, Thuringian Forest looking south-west"},
  {"Warnemuende-NW", 54.1803, 12.0808, "Warnemünde, Baltic coast looking north-west"},
  {"Wasserkuppe-SW", 50.4973, 9.9427, "Wasserkuppe, Rhön looking south-west"},
};
#define N_POS (sizeof POS / sizeof *POS)

static int run(const source_ctx *ctx, intel_sink *sink) {
  char *html = feed_get_text(ctx->http, DWD_BASE, 30000);
  if (!html || !strstr(html, "href=\"")) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] listing failed: %s\n", DWD_ID, st);
    free(html);
    return -1;
  }
  int n = 0; long unplaced = 0;
  const char *p = html;
  while ((p = strstr(p, "href=\"")) != NULL) {
    p += 6;
    const char *e = strchr(p, '"');
    if (!e) break;
    size_t L = (size_t)(e - p);
    /* a camera folder: "<Name>/" — not "../", not a file */
    if (L < 2 || L > 64 || p[L - 1] != '/' || p[0] == '.' || memchr(p, '?', L)) {
      p = e; continue;
    }
    char dir[72];
    snprintf(dir, sizeof dir, "%.*s", (int)(L - 1), p);
    p = e;
    const dwd_pos *pos = NULL;
    for (size_t i = 0; i < N_POS; i++)
      if (strcmp(POS[i].dir, dir) == 0) { pos = &POS[i]; break; }
    if (!pos) { unplaced++; fprintf(stderr, "[%s] no position for %s\n", DWD_ID, dir); continue; }
    char page[160], img[224];
    snprintf(page, sizeof page, "%s%s/", DWD_BASE, dir);
    snprintf(img, sizeof img, "%s%s/%s_latest_1200.jpg", DWD_BASE, dir, dir);
    camw_cam c = {
      .lat = pos->lat, .lon = pos->lon, .name = pos->name,
      .camera_type = "weather", .country = "DE",
      .url = page, .image_url = img,
      .operator_ = "Deutscher Wetterdienst", .region = "dwd", .camera_id = dir,
      .geo_provenance = "osiris-curated", .geo_precision = "station",
      .geo_uncertain = 1,
    };
    if (camw_upsert(ctx, sink, "dwd_webcam", &c) >= 0) n++;
  }
  camw_skipped(sink, DWD_ID, DWD_BASE, n, unplaced,
               "camera folders the server lists that have no known position");
  free(html);
  fprintf(stderr, "[%s] upserted %d cameras (%ld folders without a position)\n",
          DWD_ID, n, unplaced);
  return 0;
}

static const source_def cam_world_dwd_webcam_def = {
  .id = DWD_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: Deutscher Wetterdienst webcams (DE)",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 3600, .run = run,
  .url = DWD_BASE,
  .description = "The German Weather Service's station webcams on its "
                 "open-data server: one camera per published folder, with the "
                 "latest-frame URL; positions are the stations' (approximate).",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_dwd_webcam_def)
