/* cam_world_mlit_roadinfo.c — MLIT 道路情報提供システム road cameras (Japan).
 *
 * OSIRIS region 'japan-roads' (src/app/api/cctv/japan-roads.ts, MIT). The
 * national-road image service of the ten MLIT regional development bureaus
 * (整備局 81-90) publishes, per bureau, one page
 *   https://www.road-info-prvs.mlit.go.jp/roadinfo/pc/pcImage_<bureau>_1.html
 * whose hidden <input id="kokudoJson" value='...'> carries the bureau's whole
 * camera register as HTML-escaped JSON:
 *   { "<road>": [ { "R_<road no>": { doro_gazo_joho_kanri_id, gis_point
 *     [lon, lat], teikyo_rosen_mei, kansoku_chiten_mei, image_name,
 *     cities_name, area_name, shozaichi(_en), kyorihyo, fileList: [{
 *     get_datetime, kiki_jotai_cd, file: "<yyyymmddhhmmss>/s_<id>.jpeg" }]
 *     } }, ... ], ... }
 * Measured 2026-12-09: bureau 81 117 cameras, 82 418, 90 5; pcImage_81_2
 * answers 404, so _1 is each bureau's single page. Not read anywhere else in
 * the tree (no row names road-info-prvs, kokudoJson or doro_gazo).
 *
 * The ten bureaus are this platform's tenant table (rule 5): one that does
 * not answer is disclosed in-band, all ten failing is the run's failure.
 *
 * The camera has no page of its own, so `url` is its bureau's page (the page
 * that lists and shows it). The frame files are time-stamped
 * (img/doro_gazo/pc/<stamp>/<id>.jpeg, verified 200 image/jpeg) and
 * camera_store keeps the first stored value of every property, so the
 * newest frame is published as `latest_frame_url` / `latest_frame_at` —
 * labelled as the frame it is, not as a live still.
 *
 * Differences from OSIRIS (rule 2): OSIRIS dropped cameras whose newest
 * working frame was older than three hours, whose device state was not 1,
 * or which HEAD-probed as a stand-in card; here every listed camera with a
 * position is emitted with its device state and newest frame time.
 *
 * Each camera -> camera_upsert(..., "mlit_roadinfo"). */
#include "cam_world.inc"

#define RI_BASE "https://www.road-info-prvs.mlit.go.jp/roadinfo"
#define RI_ID   "cam-mlit-roadinfo"

static const char *const BUREAUS[] = {
  "81", "82", "83", "84", "85", "86", "87", "88", "89", "90" };
#define N_BUREAUS ((int)(sizeof BUREAUS / sizeof *BUREAUS))

/* Undo the HTML escaping of an attribute value in place. */
static void unescape_attr(char *s) {
  static const struct { const char *e; char c; } ENT[] = {
    { "&quot;", '"' }, { "&#039;", '\'' }, { "&#39;", '\'' },
    { "&lt;", '<' }, { "&gt;", '>' }, { "&amp;", '&' } };
  char *w = s;
  for (const char *r = s; *r;) {
    int hit = 0;
    if (*r == '&')
      for (size_t i = 0; i < sizeof ENT / sizeof *ENT; i++) {
        size_t L = strlen(ENT[i].e);
        if (strncmp(r, ENT[i].e, L) == 0) { *w++ = ENT[i].c; r += L; hit = 1; break; }
      }
    if (!hit) *w++ = *r++;
  }
  *w = 0;
}

static double strnum(const cJSON *v) {
  if (cJSON_IsNumber(v)) return v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring[0]) {
    char *end; double d = strtod(v->valuestring, &end);
    if (end != v->valuestring) return d;
  }
  return NAN;
}

static int emit_cam(const source_ctx *ctx, intel_sink *sink, const cJSON *cam,
                    const char *bureau, const char *page, long *nogeo) {
  const cJSON *gp = cJSON_GetObjectItem(cam, "gis_point");
  double lon = cJSON_IsArray(gp) ? strnum(cJSON_GetArrayItem(gp, 0)) : NAN; /* exhaustive-ok: [lon, lat] pair */
  double lat = cJSON_IsArray(gp) ? strnum(cJSON_GetArrayItem(gp, 1)) : NAN;
  if (!camw_geo_ok(lat, lon)) { (*nogeo)++; return -1; }
  const char *id = jo_sv(cam, "doro_gazo_joho_kanri_id");
  const char *road = jo_sv(cam, "teikyo_rosen_mei");
  const char *place = jo_sv(cam, "kansoku_chiten_mei");
  if (!place || !*place) place = jo_sv(cam, "image_name");
  char name[320];
  if (road && *road && place && *place) snprintf(name, sizeof name, "%s %s", road, place);
  else snprintf(name, sizeof name, "%s", (place && *place) ? place
                                         : (road && *road) ? road : "MLIT road camera");

  /* Newest frame: fileList is newest-first; the frame URL is the full-size
   * image beside the listed s_ thumbnail. */
  char frame[256] = "", state[16] = "";
  const char *frame_at = NULL;
  const cJSON *fl = cJSON_GetObjectItem(cam, "fileList");
  /* exhaustive-ok: fileList is the camera's frame history, newest first; the
   * newest is the camera's frame and the history's length is published as
   * frame_count (older frames are older pictures of the same camera). */
  const cJSON *f0 = cJSON_IsArray(fl) ? cJSON_GetArrayItem(fl, 0) : NULL; /* exhaustive-ok: newest frame; history length is frame_count */
  char nframes[16] = "";
  if (cJSON_IsArray(fl)) snprintf(nframes, sizeof nframes, "%d", cJSON_GetArraySize(fl));
  if (f0) {
    frame_at = jo_sv(f0, "get_datetime");
    const cJSON *ks = cJSON_GetObjectItem(f0, "kiki_jotai_cd");
    if (cJSON_IsNumber(ks)) snprintf(state, sizeof state, "%.0f", ks->valuedouble);
    else if (cJSON_IsString(ks)) snprintf(state, sizeof state, "%s", ks->valuestring);
    const char *file = jo_sv(f0, "file");          /* "<stamp>/s_<id>.jpeg" */
    const char *sl = file ? strchr(file, '/') : NULL;
    if (sl && strncmp(sl + 1, "s_", 2) == 0)
      snprintf(frame, sizeof frame, "%s/img/doro_gazo/pc/%.*s/%s", RI_BASE,
               (int)(sl - file), file, sl + 3);
  }
  cJSON *cities = cJSON_GetObjectItem(cam, "cities_name");
  /* Cameras sharing a point (two directions on one pole: 6 of 1926 on
   * 2026-12-09) would share a uid if the bureau page alone were the link, so
   * the link names the camera in a fragment the page ignores. */
  char link[512];
  snprintf(link, sizeof link, "%s#%s", page, id ? id : name);
  cam_kv more[15] = {
    { .k = "frame_count", .sv = nframes[0] ? nframes : NULL },
    { .k = "bureau_code", .sv = bureau },
    { .k = "office_code", .sv = jo_sv(cam, "jimusho_cd") },
    { .k = "prefecture_code", .sv = jo_sv(cam, "todofuken_cd") },
    { .k = "city", .sv = cJSON_IsString(cities) ? cities->valuestring : NULL },
    { .k = "city_code", .sv = jo_sv(cam, "cities_cd") },
    { .k = "area_name", .sv = jo_sv(cam, "area_name") },
    { .k = "road", .sv = road },
    { .k = "image_name", .sv = jo_sv(cam, "image_name") },
    { .k = "address", .sv = jo_sv(cam, "shozaichi") },
    { .k = "address_en", .sv = jo_sv(cam, "shozaichi_en") },
    { .k = "kilometre_post", .sv = jo_sv(cam, "kyorihyo") },
    { .k = "latest_frame_url", .sv = frame[0] ? frame : NULL },
    { .k = "latest_frame_at", .sv = frame_at },
    { .k = "device_state", .sv = state[0] ? state : NULL },
  };
  camw_cam c = {
    .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
    .country = "JP", .url = link,
    .operator_ = "MLIT road information service (道路情報提供システム)",
    .region = "japan-roads", .camera_id = id,
    .geo_provenance = "operator-published", .geo_precision = "exact",
    .more = more, .nmore = 15,
  };
  return camw_upsert(ctx, sink, "mlit_roadinfo", &c);
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int n = 0, ok = 0; long nogeo = 0;
  for (int b = 0; b < N_BUREAUS; b++) {
    char page[160];
    snprintf(page, sizeof page, "%s/pc/pcImage_%s_1.html", RI_BASE, BUREAUS[b]);
    char *html = feed_get_text(ctx->http, page, 40000);
    if (!html) {
      char st[96]; camw_last_status(st, sizeof st);
      camw_tenant_failed(sink, RI_ID, BUREAUS[b], page, st);
      continue;
    }
    const char *tag = strstr(html, "id=\"kokudoJson\"");
    const char *v = tag ? strstr(tag, "value='") : NULL;
    const char *ve = v ? strchr(v + 7, '\'') : NULL;
    cJSON *roads = NULL;
    if (ve) {
      char *val = strndup(v + 7, (size_t)(ve - (v + 7)));
      if (val) { unescape_attr(val); roads = cJSON_Parse(val); free(val); }
    }
    if (!cJSON_IsObject(roads)) {
      camw_tenant_failed(sink, RI_ID, BUREAUS[b], page,
                         "a page without a parseable kokudoJson register");
      cJSON_Delete(roads); free(html);
      continue;
    }
    ok++;
    const cJSON *road;
    cJSON_ArrayForEach(road, roads) {
      if (!cJSON_IsArray(road)) continue;
      const cJSON *entry;
      cJSON_ArrayForEach(entry, road) {
        const cJSON *cam;
        cJSON_ArrayForEach(cam, entry)
          if (cJSON_IsObject(cam) &&
              emit_cam(ctx, sink, cam, BUREAUS[b], page, &nogeo) >= 0) n++;
      }
    }
    cJSON_Delete(roads);
    free(html);
  }
  if (ok == 0) {
    fprintf(stderr, "[%s] no bureau answered\n", RI_ID);
    return -1;
  }
  camw_skipped(sink, RI_ID, RI_BASE, n, nogeo,
               "cameras listed without a gis_point");
  fprintf(stderr, "[%s] upserted %d cameras from %d/%d bureaus (%ld without "
          "position)\n", RI_ID, n, ok, N_BUREAUS, nogeo);
  return 0;
}

static const source_def cam_world_mlit_roadinfo_def = {
  .id = RI_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: MLIT road-information cameras (JP national roads)",
  .layer = "cameras", .category = "infrastructure", .type = "scraped",
  .update_interval_sec = 3600, .run = run,
  .url = RI_BASE "/pc/pcImage_81_1.html",
  .description = "National-road cameras of the ten MLIT regional development "
                 "bureaus (道路情報提供システム): per-camera position, road, "
                 "place, address, kilometre post, device state and newest "
                 "frame.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_mlit_roadinfo_def)
