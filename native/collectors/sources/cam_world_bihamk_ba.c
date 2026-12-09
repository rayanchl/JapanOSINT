/* cam_world_bihamk_ba.c — BIHAMK road cameras (Bosnia and Herzegovina).
 *
 * OSIRIS region 'bosnia' (src/app/api/cctv/bosnia.ts, MIT). BIHAMK (the
 * national automobile club, which runs the country's road-condition service)
 * publishes each camera's current frame at
 *   https://video-nadzor.bihamk.ba/videosurveillence/<KEY>.jpg
 * but no machine-readable index of the cameras: the keys and positions below
 * are the ones OSIRIS catalogued (curated, not operator coordinates — carried
 * as geo_provenance "osiris-curated", geo_uncertain).
 *
 * Ask before asserting: every run GETs each frame. A key whose frame answers
 * >= 400 is not published as a camera, and the count of those is stated
 * in-band; each published record carries the status it was checked with
 * (url_http_status). Measured 2026-12-09: all 7 frames 200 image/jpeg.
 *
 * Each camera -> camera_upsert(..., "bihamk_ba"). */
#include "cam_world.inc"
#include "core/httpclient.h"

#define BIH_BASE "https://video-nadzor.bihamk.ba/videosurveillence/"
#define BIH_ID   "cam-bihamk-ba"

typedef struct { const char *key, *name, *city; double lat, lon; } bih_cam;

static const bih_cam CAMS[] = {
  {"SKENDERIJA", "Skenderija", "Sarajevo", 43.85516, 18.41392},
  {"STUP", "Stup interchange (HECO)", "Sarajevo", 43.84289, 18.32884},
  {"MAKLJEN", "Makljen pass", "Prozor-Rama", 43.84496, 17.59376},
  {"BIJACA", "Bijača border crossing", "Ljubuški", 43.12298, 17.57458},
  {"IZACIC", "Izačić border crossing", "Bihać", 44.87481, 15.76417},
  {"KAMENSKO", "Kamensko border crossing", "Livno", 43.61124, 16.97702},
  {"BROD1", "Brod border crossing, entering Bosnia and Herzegovina", "Brod", 45.15676, 18.00185},
};
#define N_CAMS (sizeof CAMS / sizeof *CAMS)

/* GET (several hosts answer 405 to HEAD); the HTTP status, 0 = no answer. */
static long url_alive(http_client *http, const char *url) {
  http_response r = {0};
  int rc = http_request(http, "GET", url, NULL, NULL, 0, 8000, 0, &r);
  long st = (rc == 0) ? r.status : 0;
  http_response_free(&r);
  return st;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int n = 0, answered = 0; long dead = 0;
  for (size_t i = 0; i < N_CAMS; i++) {
    const bih_cam *b = &CAMS[i];
    char img[160];
    snprintf(img, sizeof img, "%s%s.jpg", BIH_BASE, b->key);
    long st = url_alive(ctx->http, img);
    if (st > 0) answered++;
    if (st == 0 || st >= 400) { dead++; continue; }
    char stb[24]; snprintf(stb, sizeof stb, "%ld", st);
    cam_kv more[2] = {
      { .k = "city", .sv = b->city },
      { .k = "url_http_status", .sv = stb },
    };
    camw_cam c = {
      .lat = b->lat, .lon = b->lon, .name = b->name, .camera_type = "traffic",
      .country = "BA", .url = img, .image_url = img,
      .operator_ = "BIHAMK", .region = "bosnia", .camera_id = b->key,
      .geo_provenance = "osiris-curated", .geo_precision = "site",
      .geo_uncertain = 1, .more = more, .nmore = 2,
    };
    if (camw_upsert(ctx, sink, "bihamk_ba", &c) >= 0) n++;
  }
  if (answered == 0) {
    fprintf(stderr, "[%s] no frame answered\n", BIH_ID);
    return -1;
  }
  if (dead > 0)
    jo_truncation_notice(sink, BIH_ID, BIH_BASE, n, (long)N_CAMS,
                         "catalogued cameras whose frame did not answer 2xx/3xx this run",
                         "none if transient; a key that stays dead has been retired by BIHAMK");
  fprintf(stderr, "[%s] upserted %d of %d cameras (%ld frames not answering)\n",
          BIH_ID, n, (int)N_CAMS, dead);
  return 0;
}

static const source_def cam_world_bihamk_ba_def = {
  .id = BIH_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: BIHAMK road cameras (BA)",
  .layer = "cameras", .category = "infrastructure", .type = "dataset",
  .update_interval_sec = 3600, .run = run,
  .url = BIH_BASE,
  .description = "BIHAMK's road and border-crossing cameras in Bosnia and "
                 "Herzegovina: current frame URL per camera, each checked live "
                 "every run; positions are curated (approximate).",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_bihamk_ba_def)
