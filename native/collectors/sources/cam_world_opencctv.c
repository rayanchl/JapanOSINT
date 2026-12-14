/* cam_world_opencctv.c — the OpenCCTV public camera directory (opencctv.org).
 *
 * OSIRIS regions 'eastasia', 'seasia', 'westasia' and 'turkey'
 * (src/app/api/cctv/opencctv.ts and turkey.ts, MIT) are four bounding boxes
 * cut out of ONE directory, read through two endpoints:
 *
 *   GET  /api/cameras/markers   the whole index as parallel arrays
 *                               {"ids":[...],"lats":[...],"lngs":[...]}
 *   POST /api/cameras/batch     {"ids":[<= 50 ids]} -> the camera records
 *                               (id, name, city, country, lat, lng,
 *                               feed_url, feed_type, source, active,
 *                               cache_buster_breaks_url)
 *
 * Rule 5: one platform, one source. The OSIRIS boxes and per-region caps
 * (1200 / 800 / 600 / 2000 sampled ids) are not a tenant table but a sample
 * of one index, so this source reads the WHOLE index and every record in it
 * (rule 2), keeping the OSIRIS region a camera falls in as `region`
 * (turkey box first, as OSIRIS excluded it from westasia).
 *
 * REACHABILITY (measured 2026-12-09): /api/cameras/markers answers HTTP 403
 * {"error":"Unauthorized"} to every agent core/host_agents.def offers — the
 * engine agent, HA_NOCOLLECTOR, HA_CONTACT, HA_COMPAT and HA_BROWSER — while
 * the site's home page answers 200. The refusal is an authorization check,
 * not an agent filter, so no host_agents.def entry is added. Kept and listed
 * in docs/down-sources.tsv (rule 1b): it answered OSIRIS before. The record
 * shapes below are OSIRIS's and have NOT been read by this collector yet.
 *
 * Each camera -> camera_upsert(..., "opencctv"). */
#include "cam_world.inc"

#define OCC_MARKERS "https://opencctv.org/api/cameras/markers"
#define OCC_BATCH   "https://opencctv.org/api/cameras/batch"
#define OCC_ID      "cam-opencctv"
#define OCC_BATCH_N 50

static const char *const JSON_HDRS[] = {
  "Content-Type: application/json", "Accept: application/json", NULL };

typedef struct { const char *key; double s, n, w, e; } occ_box;
/* OSIRIS's boxes, in its precedence: turkey is carved out of westasia. */
static const occ_box BOXES[] = {
  { "turkey",   35.5, 42.5, 25.5, 45.0 },
  { "eastasia", 18.0, 46.0, 73.5, 146.0 },
  { "seasia",  -11.0, 24.0, 92.0, 130.0 },
  { "westasia",  5.0, 56.0, 25.0, 92.0 },
};

static const char *region_of(double lat, double lon) {
  for (size_t i = 0; i < sizeof BOXES / sizeof *BOXES; i++)
    if (lat > BOXES[i].s && lat < BOXES[i].n && lon > BOXES[i].w && lon < BOXES[i].e)
      return BOXES[i].key;
  return NULL;
}

static int emit_rec(const source_ctx *ctx, intel_sink *sink, const cJSON *rec,
                    long *nogeo) {
  const cJSON *la = cJSON_GetObjectItem(rec, "lat"), *lo = cJSON_GetObjectItem(rec, "lng");
  double lat = cJSON_IsNumber(la) ? la->valuedouble : NAN;
  double lon = cJSON_IsNumber(lo) ? lo->valuedouble : NAN;
  if (!camw_geo_ok(lat, lon)) { (*nogeo)++; return -1; }
  char id[48] = "", active[16] = "";
  const cJSON *iv = cJSON_GetObjectItem(rec, "id");
  if (cJSON_IsNumber(iv)) snprintf(id, sizeof id, "%.0f", iv->valuedouble);
  else if (cJSON_IsString(iv)) snprintf(id, sizeof id, "%s", iv->valuestring);
  const cJSON *av = cJSON_GetObjectItem(rec, "active");
  if (cJSON_IsNumber(av)) snprintf(active, sizeof active, "%.0f", av->valuedouble);
  else if (cJSON_IsBool(av)) snprintf(active, sizeof active, "%d", cJSON_IsTrue(av));
  const char *feed = jo_sv(rec, "feed_url"), *ftype = jo_sv(rec, "feed_type");
  /* Only an http(s) feed is a link; OpenCCTV's own schemes (singapore://,
   * jma-volcam://, ipcamlive://) are kept as data, not offered as a URL. */
  int http = feed && (strncmp(feed, "http://", 7) == 0 || strncmp(feed, "https://", 8) == 0);
  int still = ftype && (strcmp(ftype, "image") == 0 || strcmp(ftype, "IMAGE") == 0);
  const char *nm = jo_sv(rec, "name"), *city = jo_sv(rec, "city");
  const char *src = jo_sv(rec, "source");
  char oper[200];
  if (src && *src) snprintf(oper, sizeof oper, "OpenCCTV / %s", src);
  else snprintf(oper, sizeof oper, "OpenCCTV");
  const cJSON *cb = cJSON_GetObjectItem(rec, "cache_buster_breaks_url");
  cam_kv more[6] = {
    { .k = "feed_url", .sv = feed },
    { .k = "feed_type", .sv = ftype },
    { .k = "city", .sv = city },
    { .k = "upstream_source", .sv = src },
    { .k = "active", .sv = active[0] ? active : NULL },
    { .k = "cache_buster_breaks_url", .is_bool = cJSON_IsBool(cb), .bv = cJSON_IsTrue(cb),
      .is_null = !cJSON_IsBool(cb) },
  };
  camw_cam c = {
    .lat = lat, .lon = lon,
    .name = (nm && *nm) ? nm : (city && *city) ? city : "OpenCCTV camera",
    .camera_type = "webcam",
    /* OpenCCTV's own country string, verbatim (its format is unread). */
    .country = jo_sv(rec, "country"),
    .url = http ? feed : NULL,
    .image_url = (http && still) ? feed : NULL,
    .stream_url = (http && !still) ? feed : NULL,
    .operator_ = oper, .region = region_of(lat, lon),
    .camera_id = id[0] ? id : NULL,
    .geo_provenance = "opencctv-directory", .geo_precision = "as-published",
    .more = more, .nmore = 6,
  };
  return camw_upsert(ctx, sink, "opencctv", &c);
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  cJSON *idx = feed_get_json_h(ctx->http, OCC_MARKERS,
                               (const char *const[]){ "Accept: application/json", NULL },
                               60000);
  cJSON *ids = idx ? cJSON_GetObjectItem(idx, "ids") : NULL;
  if (!cJSON_IsArray(ids)) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] markers index fetch failed: %s\n", OCC_ID, st);
    cJSON_Delete(idx);
    return -1;
  }
  int total = cJSON_GetArraySize(ids);
  int n = 0; long nogeo = 0, batch_fail = 0, ids_unread = 0;
  for (int off = 0; off < total; off += OCC_BATCH_N) {
    cJSON *body = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(body, "ids");
    for (int i = off; i < total && i < off + OCC_BATCH_N; i++)
      cJSON_AddItemToArray(arr, cJSON_Duplicate(cJSON_GetArrayItem(ids, i), 1));
    char *bs = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    cJSON *recs = bs ? feed_post_json(ctx->http, OCC_BATCH, bs, JSON_HDRS, 30000) : NULL;
    free(bs);
    int this_n = (total - off) < OCC_BATCH_N ? (total - off) : OCC_BATCH_N;
    if (!cJSON_IsArray(recs)) {
      batch_fail++; ids_unread += this_n;
      cJSON_Delete(recs);
      continue;
    }
    const cJSON *rec;
    cJSON_ArrayForEach(rec, recs)
      if (cJSON_IsObject(rec) && emit_rec(ctx, sink, rec, &nogeo) >= 0) n++;
    cJSON_Delete(recs);
  }
  if (total > 0 && batch_fail * OCC_BATCH_N >= total) {
    fprintf(stderr, "[%s] every batch request failed\n", OCC_ID);
    cJSON_Delete(idx);
    return -1;
  }
  if (ids_unread > 0) {
    cJSON *x = cJSON_CreateObject();
    if (x) { cJSON_AddNumberToObject(x, "batches_failed", (double)batch_fail);
             cJSON_AddNumberToObject(x, "ids_unread", (double)ids_unread); }
    jo_truncation_notice_ex(sink, OCC_ID, OCC_BATCH, n, total,
      "some batch requests did not answer; their cameras are absent from "
      "this run", "re-run; the next run asks every batch again", x);
  }
  camw_skipped(sink, OCC_ID, OCC_BATCH, n, nogeo, "records without lat/lng");
  cJSON_Delete(idx);
  fprintf(stderr, "[%s] upserted %d of %d indexed cameras\n", OCC_ID, n, total);
  return 0;
}

static const source_def cam_world_opencctv_def = {
  .id = OCC_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: OpenCCTV public camera directory",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 86400, .run = run,
  .url = OCC_MARKERS,
  .description = "The OpenCCTV directory of publicly published camera feeds "
                 "(the index and every record behind it): name, city, "
                 "country, position, feed URL and type, upstream source.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_opencctv_def)
