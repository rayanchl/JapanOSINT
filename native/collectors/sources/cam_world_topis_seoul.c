/* cam_world_topis_seoul.c — Seoul TOPIS traffic cameras (South Korea).
 *
 * OSIRIS region 'seoul' (src/app/api/cctv/seoul.ts, MIT). The Seoul
 * Transport Operation & Information Service map reads two endpoints, and so
 * does this collector:
 *
 *   POST /map/cctv/selectCctvList.do          the whole register: camId,
 *        camName, lat/lng (WGS84) and coordX/coordY (the city's TM grid).
 *        Measured 2026-12-09: 496 rows, "TotalRows":496 — one answer, no
 *        paging.
 *   POST /map/selectCctvInfo.do  camId=<id>&cctvSourceCd=HP
 *        the detail behind each hit: the camera's HLS stream (hlsUrl, plus
 *        the alternate remark5 stream), road name, governing agency, axis
 *        and section codes. OSIRIS asked this only when a viewer opened a
 *        camera; rule 2 reads the detail behind every hit, so the run makes
 *        one request per camera and the interval is six hours.
 *
 * Differences from OSIRIS (rule 2): no Seoul bounding-box filter and no
 * camId shape filter — every listed camera with a position is emitted. A
 * camera whose detail did not answer is still emitted (from the list) and
 * counted in-band.
 *
 * Each camera -> camera_upsert(..., "seoul_topis"). */
#include "cam_world.inc"

#define TOPIS_LIST   "https://topis.seoul.go.kr/map/cctv/selectCctvList.do"
#define TOPIS_DETAIL "https://topis.seoul.go.kr/map/selectCctvInfo.do"
#define TOPIS_ID     "cam-seoul-topis"

static const char *const FORM_HDRS[] = {
  "Content-Type: application/x-www-form-urlencoded",
  "Accept: application/json", NULL };

static double numval(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  if (cJSON_IsNumber(v)) return v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring[0]) {
    char *end; double d = strtod(v->valuestring, &end);
    if (end != v->valuestring) return d;
  }
  return NAN;
}

/* camName carries leading blanks and doubled spaces: collapse them. */
static void tidy(const char *in, char *out, size_t cap) {
  size_t o = 0; int sp = 0;
  if (!in) { out[0] = 0; return; }
  for (const char *p = in; *p && o + 1 < cap; p++) {
    if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') { sp = 1; continue; }
    if (sp && o) out[o++] = ' ';
    sp = 0;
    if (o + 1 < cap) out[o++] = *p;
  }
  out[o] = 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  cJSON *doc = feed_post_json(ctx->http, TOPIS_LIST, "", FORM_HDRS, 30000);
  cJSON *rows = doc ? cJSON_GetObjectItem(doc, "rows") : NULL;
  if (!cJSON_IsArray(rows) || cJSON_GetArraySize(rows) == 0) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] list fetch failed: %s\n", TOPIS_ID, st);
    cJSON_Delete(doc);
    return -1;
  }
  int n = 0; long nogeo = 0, nodetail = 0;
  const cJSON *r;
  cJSON_ArrayForEach(r, rows) {
    double lat = numval(r, "lat"), lon = numval(r, "lng");
    if (!camw_geo_ok(lat, lon)) { nogeo++; continue; }
    char id[32]; id[0] = 0;
    const cJSON *idv = cJSON_GetObjectItem(r, "camId");
    if (cJSON_IsString(idv)) snprintf(id, sizeof id, "%s", idv->valuestring);
    else if (cJSON_IsNumber(idv)) snprintf(id, sizeof id, "%.0f", idv->valuedouble);
    char name[256]; tidy(jo_sv(r, "camName"), name, sizeof name);
    if (!name[0]) snprintf(name, sizeof name, "Seoul camera %s", id);

    /* The detail behind the hit. */
    cJSON *det = NULL;
    const cJSON *d = NULL;
    if (id[0]) {
      char body[96];
      snprintf(body, sizeof body, "camId=%s&cctvSourceCd=HP", id);
      det = feed_post_json(ctx->http, TOPIS_DETAIL, body, FORM_HDRS, 15000);
      const cJSON *drows = det ? cJSON_GetObjectItem(det, "rows") : NULL;
      d = cJSON_IsArray(drows) ? cJSON_GetArrayItem(drows, 0) : NULL; /* exhaustive-ok: detail for ONE camId answers one row */
    }
    if (!d) nodetail++;
    const char *hls = d ? jo_sv(d, "hlsUrl") : NULL;
    const char *gvr = d ? jo_sv(d, "gvrNm") : NULL;
    char tmx[32] = "", tmy[32] = "";
    double cx = numval(r, "coordX"), cy = numval(r, "coordY");
    if (isfinite(cx)) snprintf(tmx, sizeof tmx, "%.2f", cx);
    if (isfinite(cy)) snprintf(tmy, sizeof tmy, "%.2f", cy);
    cam_kv more[11] = {
      { .k = "tm_x", .sv = tmx[0] ? tmx : NULL },
      { .k = "tm_y", .sv = tmy[0] ? tmy : NULL },
      { .k = "road_name", .sv = d ? jo_sv(d, "roadNm") : NULL },
      { .k = "governing_agency", .sv = gvr },
      { .k = "governing_agency_code", .sv = d ? jo_sv(d, "gvrCd") : NULL },
      { .k = "stream_url_alt", .sv = d ? jo_sv(d, "remark5") : NULL },
      { .k = "rtsp_url", .sv = d ? jo_sv(d, "rtspUrl") : NULL },
      { .k = "section_id", .sv = d ? jo_sv(d, "sectionId") : NULL },
      { .k = "axis_direction", .sv = d ? jo_sv(d, "axisDirCd") : NULL },
      { .k = "channel_id", .sv = d ? jo_sv(d, "chnId") : NULL },
      { .k = "detail_status", .sv = d ? "read" : "detail did not answer" },
    };
    camw_cam c = {
      .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
      .country = "KR", .url = hls, .stream_url = hls,
      .operator_ = (gvr && *gvr) ? gvr : "Seoul TOPIS",
      .region = "seoul", .camera_id = id[0] ? id : NULL,
      .geo_provenance = "operator-published", .geo_precision = "exact",
      .more = more, .nmore = 11,
    };
    if (camw_upsert(ctx, sink, "seoul_topis", &c) >= 0) n++;
    cJSON_Delete(det);
  }
  camw_skipped(sink, TOPIS_ID, TOPIS_LIST, n, nogeo,
               "cameras the register lists without lat/lng");
  if (nodetail > 0) {
    cJSON *x = cJSON_CreateObject();
    if (x) cJSON_AddNumberToObject(x, "details_unanswered", (double)nodetail);
    jo_truncation_notice_ex(sink, TOPIS_ID, TOPIS_DETAIL, n, -1,
      "the per-camera detail (stream URL, road, agency) did not answer for "
      "some cameras; they are emitted from the list without those fields",
      "re-run; the next run asks every camera's detail again", x);
  }
  cJSON_Delete(doc);
  fprintf(stderr, "[%s] upserted %d cameras (%ld without position, %ld "
          "without detail)\n", TOPIS_ID, n, nogeo, nodetail);
  return 0;
}

static const source_def cam_world_topis_seoul_def = {
  .id = TOPIS_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: Seoul TOPIS traffic cameras (KR)",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 21600, .run = run,
  .url = TOPIS_LIST,
  .description = "Seoul Transport Operation & Information Service traffic "
                 "cameras: per-camera WGS84 position, name, HLS live stream, "
                 "road and governing agency (list plus per-camera detail).",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_topis_seoul_def)
