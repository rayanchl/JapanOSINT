/* cam_world_daegu.c — Daegu Metropolitan City traffic cameras (South Korea).
 *
 * OSIRIS region 'daegu' (src/app/api/cctv/daegu.ts, MIT). The city's traffic
 * map (car.daegu.go.kr) loads its camera register with
 *   POST /map/ajax/getCCTVList/   body fac_typ_cd=04
 * and answers {"result":[{facTypCd, facSn, facNm, facStatCd, addressCd,
 * useYn, coordX (lon), coordY (lat), uptDate, cctvNo, cctv}, ...]}. A bare
 * GET of that path is the 404 the first probe met; the POST answers
 * (measured 2026-12-09: 186 rows, 177 with facTypCd 04 and 9 with 05 — the
 * fac_typ_cd=04 request returns both types, fac_typ_cd=05 returns the 9).
 *
 * The live stream is the city's Wowza server, one channel per camera:
 *   https://carcctv.daegu.go.kr/live<app>/_definst_/ch<cctv>.stream/playlist.m3u8
 * with app 1 for channels 1-75, 2 for 76-150, 3 for 151-255 and 4 above —
 * the split OSIRIS read off the city's player. Measured 2026-12-09: ch1 on
 * live1 and ch271 (a facTypCd 05 row) on live4 both answer 200.
 *
 * Differences from OSIRIS (rule 2): OSIRIS kept only facTypCd 04 rows with
 * useYn 'Y' inside a Daegu bounding box; here every row with a position is
 * emitted, with fac_type / use_yn / status recorded on the camera.
 *
 * Each camera -> camera_upsert(..., "daegu_traffic"). */
#include "cam_world.inc"

#define DAEGU_LIST "https://car.daegu.go.kr/map/ajax/getCCTVList/"
#define DAEGU_ID   "cam-daegu-traffic"

static const char *const FORM_HDRS[] = {
  "Content-Type: application/x-www-form-urlencoded",
  "Accept: application/json", NULL };

static int run(const source_ctx *ctx, intel_sink *sink) {
  cJSON *doc = feed_post_json(ctx->http, DAEGU_LIST, "fac_typ_cd=04",
                              FORM_HDRS, 30000);
  cJSON *rows = doc ? cJSON_GetObjectItem(doc, "result") : NULL;
  if (!cJSON_IsArray(rows) || cJSON_GetArraySize(rows) == 0) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] fetch failed: %s\n", DAEGU_ID, st);
    cJSON_Delete(doc);
    return -1;
  }
  int n = 0; long nogeo = 0;
  const cJSON *r;
  cJSON_ArrayForEach(r, rows) {
    const cJSON *jx = cJSON_GetObjectItem(r, "coordX");
    const cJSON *jy = cJSON_GetObjectItem(r, "coordY");
    double lon = cJSON_IsNumber(jx) ? jx->valuedouble : NAN;
    double lat = cJSON_IsNumber(jy) ? jy->valuedouble : NAN;
    if (!camw_geo_ok(lat, lon)) { nogeo++; continue; }
    const cJSON *ch = cJSON_GetObjectItem(r, "cctv");
    int chan = cJSON_IsNumber(ch) ? (int)ch->valuedouble : 0;
    char stream[160]; stream[0] = 0;
    if (chan >= 1 && chan <= 300) {
      int app = chan <= 75 ? 1 : chan <= 150 ? 2 : chan <= 255 ? 3 : 4;
      snprintf(stream, sizeof stream,
               "https://carcctv.daegu.go.kr/live%d/_definst_/ch%d.stream/"
               "playlist.m3u8", app, chan);
    }
    char sn[32] = "", chs[16] = "";
    const cJSON *fs = cJSON_GetObjectItem(r, "facSn");
    const char *ftype = jo_sv(r, "facTypCd");
    if (cJSON_IsNumber(fs))
      snprintf(sn, sizeof sn, "%s-%.0f", ftype ? ftype : "", fs->valuedouble);
    if (chan) snprintf(chs, sizeof chs, "%d", chan);
    const char *nm = jo_sv(r, "facNm");
    char name[200];
    if (nm && *nm) snprintf(name, sizeof name, "%s", nm);
    else snprintf(name, sizeof name, "Daegu camera %s", chs[0] ? chs : sn);
    cam_kv more[7] = {
      { .k = "fac_type", .sv = ftype },
      { .k = "fac_status", .sv = jo_sv(r, "facStatCd") },
      { .k = "use_yn", .sv = jo_sv(r, "useYn") },
      { .k = "address_code", .sv = jo_sv(r, "addressCd") },
      { .k = "updated", .sv = jo_sv(r, "uptDate") },
      { .k = "cctv_no", .sv = jo_sv(r, "cctvNo") },
      { .k = "channel", .sv = chs[0] ? chs : NULL },
    };
    camw_cam c = {
      .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
      .country = "KR", .url = stream[0] ? stream : NULL,
      .stream_url = stream[0] ? stream : NULL,
      .operator_ = "Daegu Metropolitan City", .region = "daegu",
      .camera_id = sn[0] ? sn : NULL,
      .geo_provenance = "operator-published", .geo_precision = "exact",
      .more = more, .nmore = 7,
    };
    if (camw_upsert(ctx, sink, "daegu_traffic", &c) >= 0) n++;
  }
  camw_skipped(sink, DAEGU_ID, DAEGU_LIST, n, nogeo,
               "register rows without coordX/coordY");
  cJSON_Delete(doc);
  fprintf(stderr, "[%s] upserted %d cameras (%ld without position)\n",
          DAEGU_ID, n, nogeo);
  return 0;
}

static const source_def cam_world_daegu_def = {
  .id = DAEGU_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: Daegu traffic cameras (KR)",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 3600, .run = run,
  .url = DAEGU_LIST,
  .description = "Daegu Metropolitan City traffic-information cameras: "
                 "per-camera position, name, facility type and status, and the "
                 "city's HLS live stream per channel.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_daegu_def)
