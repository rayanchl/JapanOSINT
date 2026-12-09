/* cam_world_usgs.c — the two USGS camera networks OSIRIS shows (regions
 * usgs-rivers and usgs-volcanoes; stale clone server/src/world/cameras/
 * regions/usgs-rivers.js, usgs-volcanoes.js; OSIRIS is MIT, see
 * server/src/world/OSIRIS-LICENSE.txt). Two different USGS services, so two
 * sources in one file (one family: USGS camera networks).
 *
 *  cam-usgs-nims    HIVIS / NIMS river cameras:
 *                   https://api.waterdata.usgs.gov/nims/v0/cameras?enabled=true
 *                   a JSON list; each row names its own image directories
 *                   (overlayDir, thumbDir, smallDir, tlDir) and the newest
 *                   image time. The still is <overlayDir><camId>_newest.jpg,
 *                   the file name the NIMS viewer reads from that directory.
 *  cam-usgs-ashcam  AVO/CVO/HVO volcano webcams:
 *                   https://volcview.wr.usgs.gov/ashcam-api/webcamApi/webcams
 *                   {webcams:[...]} with currentImageUrl, externalUrl, the
 *                   volcano, bearing, elevation and image timestamps.
 *
 * Differences from OSIRIS, toward keeping data (rule 2): OSIRIS dropped hidden
 * NIMS cameras, cameras whose newest image was older than three hours,
 * cameras at a duplicate coordinate, and ashcams without images. Each is
 * emitted here with the flag/time as data (hide_cam, newest_image, has_images,
 * last_image_timestamp). */
#include "cam_world_am.inc"
#include "lib/feedlib.h"

static const char *NIMS_URL =
  "https://api.waterdata.usgs.gov/nims/v0/cameras?enabled=true";
static const char *ASHCAM_URL =
  "https://volcview.wr.usgs.gov/ashcam-api/webcamApi/webcams";

static int fail(intel_sink *sink, const source_ctx *ctx, const char *region,
                const char *url, cJSON *j) {
  long st = j ? 200 : feed_last_json_status();
  char why[96];
  if (j) snprintf(why, sizeof why, "JSON without the expected list");
  else feed_status_describe(st, why, sizeof why);
  cw_tenant_failure(sink, ctx->source_id, region, region, url, st, why);
  cJSON_Delete(j);
  return -1;
}

static int run_nims(const source_ctx *ctx, intel_sink *sink) {
  feed_last_json_status_reset();
  cJSON *j = feed_get_json(ctx->http, NIMS_URL, 90000);
  if (!cJSON_IsArray(j)) return fail(sink, ctx, "usgs-rivers", NIMS_URL, j);
  int returned = 0, stored = 0, unplaced = 0;
  const cJSON *c;
  cJSON_ArrayForEach(c, j) {
    returned++;
    const char *id = cw_js(c, "camId");
    double lat, lon;
    if (!id || !*id || !cw_jn(c, "lat", &lat) || !cw_jn(c, "lng", &lon) ||
        !cw_ll_ok(lat, lon)) { unplaced++; continue; }
    const char *od = cw_js(c, "overlayDir");
    char img[600] = "";
    if (od && strncmp(od, "https://", 8) == 0)
      snprintf(img, sizeof img, "%s%s%s_newest.jpg", od,
               od[strlen(od) - 1] == '/' ? "" : "/", id);
    char page[300];
    const char *nwis = cw_js(c, "nwisId");
    /* the camera's own HIVIS page */
    snprintf(page, sizeof page,
             "https://apps.usgs.gov/hivis/camera/%s", id);
    const char *name = cw_js(c, "camName");
    if (!name || !*name) name = cw_js(c, "camDesc");
    cam_kv ex[CW_MAX_EXTRA];
    int ne = 0;
    cw_str(ex, &ne, "url", page);               /* MUST be first */
    cw_str(ex, &ne, "image_url", img);
    cw_str(ex, &ne, "snapshot_url", img);
    cw_str(ex, &ne, "operator", "U.S. Geological Survey (NIMS/HIVIS)");
    cw_str(ex, &ne, "region", "usgs-rivers");
    cw_str(ex, &ne, "upstream_id", id);
    cw_str(ex, &ne, "nwis_site", nwis);
    cw_str(ex, &ne, "state", cw_js(c, "stateAbrv"));
    cw_str(ex, &ne, "newest_image", cw_js(c, "newestImageDT"));
    cw_bool(ex, &ne, "hide_cam",
            cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(c, "hideCam")));
    cw_str(ex, &ne, "geo_provenance", "operator-coordinates");
    cw_str(ex, &ne, "geo_precision", "exact");
    stored += cw_upsert(ctx, sink, lat, lon, name, "river", "world-usgs-nims",
                        "US", ex, ne, c, NULL);
  }
  cJSON_Delete(j);
  cw_unplaced_notice(sink, ctx->source_id, "nims", returned, stored, unplaced,
                     "camera without camId or a usable lat/lng");
  fprintf(stderr, "[%s] %d stored of %d\n", ctx->source_id, stored, returned);
  return 0;
}

static int run_ashcam(const source_ctx *ctx, intel_sink *sink) {
  feed_last_json_status_reset();
  cJSON *j = feed_get_json(ctx->http, ASHCAM_URL, 90000);
  const cJSON *rows = j ? cJSON_GetObjectItemCaseSensitive(j, "webcams") : NULL;
  if (!cJSON_IsArray(rows)) return fail(sink, ctx, "usgs-volcanoes", ASHCAM_URL, j);
  int returned = 0, stored = 0, unplaced = 0;
  const cJSON *w;
  cJSON_ArrayForEach(w, rows) {
    returned++;
    const char *code = cw_js(w, "webcamCode");
    double lat, lon;
    if (!code || !*code || !cw_jn(w, "latitude", &lat) ||
        !cw_jn(w, "longitude", &lon) || !cw_ll_ok(lat, lon)) {
      unplaced++; continue;
    }
    const char *img = cw_js(w, "currentImageUrl");
    const char *ext = cw_js(w, "externalUrl");
    const char *vn = cw_js(w, "vName");
    const char *wn = cw_js(w, "webcamName");
    char name[300];
    if (vn && *vn && wn && !strstr(wn, vn)) snprintf(name, sizeof name, "%s: %s", vn, wn);
    else snprintf(name, sizeof name, "%s", (wn && *wn) ? wn : code);
    char page[300];
    /* the camera's own volcview page */
    snprintf(page, sizeof page,
             "https://volcview.wr.usgs.gov/ashcam-gui/webcam.html?webcam=%s", code);
    cam_kv ex[CW_MAX_EXTRA];
    int ne = 0;
    cw_str(ex, &ne, "url", page);               /* MUST be first */
    cw_str(ex, &ne, "image_url", img);
    cw_str(ex, &ne, "snapshot_url", img);
    cw_str(ex, &ne, "thumbnail_url", cw_js(w, "currentThumbImageUrl"));
    cw_str(ex, &ne, "external_url", ext);
    cw_str(ex, &ne, "operator", "U.S. Geological Survey volcano observatories (Ashcam)");
    cw_str(ex, &ne, "region", "usgs-volcanoes");
    cw_str(ex, &ne, "upstream_id", code);
    cw_str(ex, &ne, "volcano", vn);
    cw_str(ex, &ne, "faa_camera", cw_js(w, "faaInd"));
    cw_str(ex, &ne, "has_images", cw_js(w, "hasImages"));
    double ts;
    if (cw_jn(w, "lastImageTimestamp", &ts)) cw_num(ex, &ne, "last_image_timestamp", ts);
    cw_str(ex, &ne, "geo_provenance", "operator-coordinates");
    cw_str(ex, &ne, "geo_precision", "exact");
    stored += cw_upsert(ctx, sink, lat, lon, name, "volcano",
                        "world-usgs-ashcam", "US", ex, ne, w, NULL);
  }
  cJSON_Delete(j);
  cw_unplaced_notice(sink, ctx->source_id, "ashcam", returned, stored, unplaced,
                     "webcam without a code or a usable latitude/longitude");
  fprintf(stderr, "[%s] %d stored of %d\n", ctx->source_id, stored, returned);
  return 0;
}

static const source_def cam_usgs_nims_def = {
  .id = "cam-usgs-nims", .collector = "camera-discovery",
  .name = "USGS river cameras (NIMS / HIVIS)",
  .update_interval_sec = 1800, .run = run_nims,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "api",
  .url = "https://api.waterdata.usgs.gov/nims/v0/cameras?enabled=true",
  .description = "Every enabled USGS stream-gauge camera in the National "
                 "Imagery Management System (HIVIS): position, NWIS site, the "
                 "newest overlay still and its time.",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_usgs_nims_def)

static const source_def cam_usgs_ashcam_def = {
  .id = "cam-usgs-ashcam", .collector = "camera-discovery",
  .name = "USGS volcano webcams (Ashcam)",
  .update_interval_sec = 1800, .run = run_ashcam,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "api",
  .url = "https://volcview.wr.usgs.gov/ashcam-api/webcamApi/webcams",
  .description = "Every webcam in the USGS Ashcam API (Alaska, Cascades and "
                 "Hawaii volcano observatories, incl. FAA weather cameras "
                 "near volcanoes): volcano, bearing, elevation, current image "
                 "and its timestamp.",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_usgs_ashcam_def)
