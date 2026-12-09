/* cam_world_aprr_fr.c — APRR / AREA motorway webcams (France).
 *
 * OSIRIS region 'france', APRR part (src/app/api/cctv/france.ts +
 * aprr.generated.ts, MIT). OSIRIS shipped a GENERATED list scraped from
 * voyage.aprr.fr/node/<id> pages. Those node pages now answer 403 behind a
 * captcha to every agent (engine, HA_NOCOLLECTOR, HA_CONTACT, HA_COMPAT and
 * HA_BROWSER all 403, 26,400-byte captcha page, measured 2026-12-09), so the
 * list is NOT ported. Instead this reads the index the operator's own map
 * reads (modules/custom/aprr_map/aprr-map-angular/aprr_map.js,
 * DrupalService.getPoiDetails), which answers the engine agent:
 *
 *   index   https://voyage.aprr.fr/api/aprr/pois/webcam
 *           -> [{id, type, entity_link, coords:{lat,lon}}]  (124 on 2026-12-09)
 *   detail  https://voyage.aprr.fr/api/aprr/pois/popin/webcam/<id>
 *           -> [{…, data:{title, video, tags, link}}]
 *
 * `video` is a Viewsurf redirect to the camera's newest 25-second clip
 * (gieat.viewsurf.com/?id=N&action=mediaRedirect). `tags` is
 * "<road>|KM <pk>|sens <direction>". Every camera in the index is emitted; a
 * camera whose detail does not answer is still emitted from the index (its
 * position and page) and counted in-band. OSIRIS dropped cameras whose
 * Viewsurf redirect pointed at the "indisponibilite" placeholder; the
 * redirect is the viewer's to follow, so it is not probed here (rule 2: the
 * camera is still there).
 *
 * Each camera -> camera_upsert(..., "aprr_fr"). */
#include "cam_world.inc"

#define APRR_ID    "cam-aprr-fr"
#define APRR_INDEX "https://voyage.aprr.fr/api/aprr/pois/webcam"
#define APRR_POPIN "https://voyage.aprr.fr/api/aprr/pois/popin/webcam/"

static double coord(cJSON *o, const char *k) {
  cJSON *v = cJSON_GetObjectItem(o, k);
  if (cJSON_IsNumber(v)) return v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring[0]) {
    char buf[64]; snprintf(buf, sizeof buf, "%s", v->valuestring);
    for (char *p = buf; *p; p++) if (*p == ',') *p = '.';   /* "48,594719" */
    char *end; double d = strtod(buf, &end);
    if (end != buf) return d;
  }
  return NAN;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  cJSON *idx = feed_get_json(ctx->http, APRR_INDEX, 30000);
  if (!cJSON_IsArray(idx)) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] index fetch failed: %s\n", APRR_ID, st);
    cJSON_Delete(idx);
    return -1;
  }
  int n = 0; long nogeo = 0, nodetail = 0;
  cJSON *p;
  cJSON_ArrayForEach(p, idx) {
    const char *id = jo_sv(p, "id");
    char idb[32];
    cJSON *idv = cJSON_GetObjectItem(p, "id");
    if (id) snprintf(idb, sizeof idb, "%s", id);
    else if (cJSON_IsNumber(idv)) snprintf(idb, sizeof idb, "%.0f", idv->valuedouble);
    else idb[0] = 0;
    cJSON *co = cJSON_GetObjectItem(p, "coords");
    double lat = coord(co, "lat"), lon = coord(co, "lon");
    if (!camw_geo_ok(lat, lon)) { nogeo++; continue; }

    cJSON *det = NULL, *data = NULL;
    if (idb[0]) {
      char durl[160];
      snprintf(durl, sizeof durl, "%s%s", APRR_POPIN, idb);
      det = feed_get_json(ctx->http, durl, 15000);
      cJSON *d0 = cJSON_IsArray(det) ? cJSON_GetArrayItem(det, 0) : NULL; /* exhaustive-ok: the popin for ONE camera id answers a one-element array */
      data = d0 ? cJSON_GetObjectItem(d0, "data") : NULL;
    }
    if (!cJSON_IsObject(data)) nodetail++;

    const char *title = data ? jo_sv(data, "title") : NULL;
    const char *video = data ? jo_sv(data, "video") : NULL;
    const char *tags  = data ? jo_sv(data, "tags") : NULL;
    /* entity_link is published as http://; the site serves https. */
    const char *link = jo_sv(p, "entity_link");
    char page[256] = "";
    if (link && strncmp(link, "http://", 7) == 0)
      snprintf(page, sizeof page, "https://%s", link + 7);
    else if (link) snprintf(page, sizeof page, "%s", link);
    char name[300];
    if (title && *title) snprintf(name, sizeof name, "%s", title);
    else snprintf(name, sizeof name, "APRR webcam %s", idb);
    cam_kv more[3] = {
      { .k = "tags", .sv = tags },
      { .k = "stream_type", .sv = video ? "mp4" : NULL },
      { .k = "detail_answered", .is_bool = 1, .bv = cJSON_IsObject(data) },
    };
    camw_cam c = {
      .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
      .country = "FR", .url = page[0] ? page : NULL, .stream_url = video,
      .operator_ = "APRR / AREA", .region = "france", .camera_id = idb,
      .geo_provenance = "operator-published", .geo_precision = "exact",
      .more = more, .nmore = 3,
    };
    if (camw_upsert(ctx, sink, "aprr_fr", &c) >= 0) n++;
    cJSON_Delete(det);
  }
  cJSON_Delete(idx);
  camw_skipped(sink, APRR_ID, APRR_INDEX, n, nogeo,
               "webcams the index lists without coordinates");
  if (nodetail > 0) {
    cJSON *x = cJSON_CreateObject();
    if (x) cJSON_AddNumberToObject(x, "details_not_answered", (double)nodetail);
    jo_truncation_notice_ex(sink, APRR_ID, APRR_POPIN, n, n,
      "some per-camera detail requests did not answer; those cameras are "
      "emitted from the index without title or stream",
      "re-run; the detail is re-read every run", x);
  }
  fprintf(stderr, "[%s] upserted %d cameras (%ld without position, %ld "
                  "without detail)\n", APRR_ID, n, nogeo, nodetail);
  return 0;
}

static const source_def cam_world_aprr_fr_def = {
  .id = APRR_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: APRR / AREA motorway webcams (France)",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 3600, .run = run,
  .url = APRR_INDEX,
  .description = "APRR and AREA motorway webcams from the operator's own map "
                 "index: per-camera position, title, road / kilometre point / "
                 "direction, page and the Viewsurf live-clip URL.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_aprr_fr_def)
