/* cam_world_ibi511.c — every camera of the IBI "511" traveller-information
 * platform, one source with a tenant table (rule 5: one service per platform).
 *
 * Port of the OSIRIS world-CCTV regions that read this stack (stale clone
 * server/src/world/cameras/regions/ibi511.js and the per-state files that call
 * it: alaska, arizona, connecticut, florida, georgia, idaho, louisiana, nevada,
 * newengland, northcarolina, pennsylvania, utah, wisconsin, canada511). OSIRIS
 * is MIT, see that tree's server/src/world/OSIRIS-LICENSE.txt.
 *
 * Every deployment serves its camera table from the same DataTables endpoint,
 * keyless:
 *     https://<host>/List/GetData/Cameras?query=<json>&lang=en
 * which pages at most 100 rows a request (whatever `length` asks) and reports
 * recordsTotal. Each row is a camera SITE: id, location/roadway/direction,
 * city/county/state, the publishing agency (`source`), a WKT WGS84 point, and
 * images[] — one per view, each with a relative still (`/map/Cctv/<id>`), an
 * optional HLS videoUrl and its flags.
 *
 * What is emitted (rule 2): every row with a position, one camera per site,
 * with every view under `views` and the whole upstream row under `upstream`.
 * OSIRIS dropped rows whose first image was disabled/blocked, rows outside a
 * state bounding box and (Idaho) neighbours' agencies; none of that is dropped
 * here — the flags are carried as data (`image_disabled`, `agency`). A row with
 * no parseable point cannot be a pin and is COUNTED in-band per tenant.
 *
 * A video URL goes into `stream_url` only when the platform says it is open
 * (isVideoAuthRequired false, videoDisabled false, and it is an .m3u8):
 * Georgia/Florida/NCDOT set isVideoAuthRequired on every row and their edges
 * answer 401 to anyone else (OSIRIS measurement); the URL itself stays in the
 * upstream record.
 *
 * Tenants NOT in the table because another row already reads this very
 * endpoint (a second reading would be a duplicate; lint dup-endpoint):
 * Manitoba, New Brunswick, Nova Scotia, Newfoundland and Labrador, Yukon and
 * Saskatchewan are read by hp3b29a_webcams.c rows (/List/GetData/Cameras).
 * Their rows are on the catalogue but not on the cameras layer.
 *
 * A tenant that fails is disclosed per tenant (cw_tenant_failure); every
 * tenant failing returns -1 so the scheduler files the fetch failure. */
#include "cam_world_am.inc"
#include "lib/feedlib.h"
#include <math.h>

typedef struct {
  const char *host;      /* no scheme: the URL is composed at run time      */
  const char *region;    /* OSIRIS region key                               */
  const char *operator_; /* the agency running the deployment               */
  const char *cc;        /* ISO 3166-1 alpha-2                              */
} ibi_tenant;

static const ibi_tenant TENANTS[] = {
  { "511.alaska.gov",     "alaska",        "Alaska DOT&PF",                  "US" },
  { "az511.gov",          "arizona",       "Arizona DOT",                    "US" },
  { "ctroads.org",        "connecticut",   "Connecticut DOT",                "US" },
  { "fl511.com",          "florida",       "Florida DOT",                    "US" },
  { "511ga.org",          "georgia",       "Georgia DOT",                    "US" },
  { "511.idaho.gov",      "idaho",         "Idaho Transportation Department","US" },
  { "511la.org",          "louisiana",     "Louisiana DOTD",                 "US" },
  { "www.nvroads.com",    "nevada",        "Nevada DOT",                     "US" },
  { "newengland511.org",  "new-england",   "New England 511 (VTrans, NHDOT, MaineDOT)", "US" },
  { "www.drivenc.gov",    "northcarolina", "North Carolina DOT",             "US" },
  { "www.511pa.com",      "pennsylvania",  "PennDOT",                        "US" },
  { "prod-ut.ibi511.com", "utah",          "Utah DOT",                       "US" },
  { "511wi.gov",          "wisconsin",     "Wisconsin DOT",                  "US" },
  { "511.gov.pe.ca",      "canada-511",    "PEI Transportation and Infrastructure", "CA" },
  /* OSIRIS `canada` reads Ontario's and Alberta's 511 through this same list
   * (regions/ontario.js, alberta.js). Their /api/v2/get/cameras, read by
   * trn_511_*_cameras.c, now wants a developer key; this list does not. */
  { "511.alberta.ca",     "canada",        "Alberta Transportation (511 Alberta)", "CA" },
  { "511on.ca",           "canada",        "Ontario Ministry of Transportation (511ON)", "CA" },
};
#define N_TENANTS ((int)(sizeof TENANTS / sizeof TENANTS[0]))

#define IBI_PAGE 100        /* the platform's own per-response ceiling       */
#define IBI_MAX_PAGES 400   /* exhaustive-ok: 40,000 rows, ~8x the largest tenant (FL 5,028); a walk that stops short of recordsTotal files a collector-truncation-notice */

/* The DataTables query OSIRIS measured (ibi511.js buildQuery), percent-encoded:
 * {"columns":[{"data":null,"name":""},{"name":"sortOrder","s":true},
 *  {"name":"roadway","s":true},{"data":3,"name":""}],
 *  "order":[{"column":1,"dir":"asc"}],"start":N,"length":100,
 *  "search":{"value":""}} */
static void ibi_url(char *out, size_t n, const char *host, int start) {
  snprintf(out, n,
    "https://%s/List/GetData/Cameras?query="
    "%%7B%%22columns%%22%%3A%%5B%%7B%%22data%%22%%3Anull%%2C%%22name%%22%%3A%%22%%22%%7D"
    "%%2C%%7B%%22name%%22%%3A%%22sortOrder%%22%%2C%%22s%%22%%3Atrue%%7D"
    "%%2C%%7B%%22name%%22%%3A%%22roadway%%22%%2C%%22s%%22%%3Atrue%%7D"
    "%%2C%%7B%%22data%%22%%3A3%%2C%%22name%%22%%3A%%22%%22%%7D%%5D"
    "%%2C%%22order%%22%%3A%%5B%%7B%%22column%%22%%3A1%%2C%%22dir%%22%%3A%%22asc%%22%%7D%%5D"
    "%%2C%%22start%%22%%3A%d%%2C%%22length%%22%%3A%d"
    "%%2C%%22search%%22%%3A%%7B%%22value%%22%%3A%%22%%22%%7D%%7D&lang=en",
    host, start, IBI_PAGE);
}

/* POINT (lon lat) */
static int parse_wkt(const char *w, double *lat, double *lon) {
  if (!w) return 0;
  const char *p = strchr(w, '(');
  if (!p) return 0;
  char *end = NULL;
  double x = strtod(p + 1, &end);
  if (!end || end == p + 1) return 0;
  char *end2 = NULL;
  double y = strtod(end, &end2);
  if (!end2 || end2 == end) return 0;
  if (!cw_ll_ok(y, x)) return 0;
  *lat = y; *lon = x;
  return 1;
}

static int is_na(const char *s) {
  return !s || !*s || strcmp(s, "N/A") == 0;
}

static int ends_m3u8(const char *u) {
  if (!u) return 0;
  const char *q = strstr(u, ".m3u8");
  return q && (q[5] == 0 || q[5] == '?');
}

/* The best label the row supports (ibi511.js cameraLabel, without dropping
 * anything): the location text, else road + direction, else the id. */
static void ibi_label(const cJSON *rec, char *out, size_t n, int id) {
  const char *loc = cw_js(rec, "location");
  const char *road = cw_js(rec, "roadway");
  const char *dir = cw_js(rec, "direction");
  if (!is_na(loc)) { snprintf(out, n, "%s", loc); return; }
  if (!is_na(road)) {
    if (!is_na(dir)) snprintf(out, n, "%s %s", road, dir);
    else snprintf(out, n, "%s", road);
    return;
  }
  snprintf(out, n, "Camera %d", id);
}

typedef struct { int *ids; int n, cap; } idset;
static int idset_add(idset *s, int id) {   /* 1 if new */
  for (int i = 0; i < s->n; i++) if (s->ids[i] == id) return 0;
  if (s->n == s->cap) {
    int nc = s->cap ? s->cap * 2 : 256;
    int *ni = realloc(s->ids, (size_t)nc * sizeof *ni);
    if (!ni) return 0;
    s->ids = ni; s->cap = nc;
  }
  s->ids[s->n++] = id;
  return 1;
}

static int emit_row(const source_ctx *ctx, intel_sink *sink,
                    const ibi_tenant *t, const cJSON *rec, int id) {
  const cJSON *ll = cJSON_GetObjectItemCaseSensitive(rec, "latLng");
  const cJSON *geo = ll ? cJSON_GetObjectItemCaseSensitive(ll, "geography")
                        : NULL;
  double lat, lon;
  if (!parse_wkt(cw_js(geo, "wellKnownText"), &lat, &lon)) return -1;

  char label[300];
  ibi_label(rec, label, sizeof label, id);

  char page[300], idbuf[32];
  const char *tip = cw_js(rec, "tooltipUrl");
  /* The upstream's own per-camera page; `{lang}` is its placeholder. */
  if (tip && *tip == '/') {
    char tp[220];
    snprintf(tp, sizeof tp, "%s", tip);
    char *lb = strstr(tp, "%7Blang%7D");
    if (lb) { memmove(lb + 2, lb + 10, strlen(lb + 10) + 1); lb[0] = 'e'; lb[1] = 'n'; }
    snprintf(page, sizeof page, "https://%s%s", t->host, tp);
  } else {
    snprintf(page, sizeof page, "https://%s/tooltip/Cameras/%d?lang=en",
             t->host, id);
  }
  snprintf(idbuf, sizeof idbuf, "%d", id);

  /* views: every image of the site */
  cJSON *views = cJSON_CreateArray();
  char first_img[300] = "", first_stream[600] = "";
  int first_disabled = 0, auth_req = 0;
  const cJSON *imgs = cJSON_GetObjectItemCaseSensitive(rec, "images");
  const cJSON *im;
  int vi = 0;
  cJSON_ArrayForEach(im, imgs) {
    const char *iu = cw_js(im, "imageUrl");
    const char *vu = cw_js(im, "videoUrl");
    const cJSON *jauth = cJSON_GetObjectItemCaseSensitive(im, "isVideoAuthRequired");
    const cJSON *jvd = cJSON_GetObjectItemCaseSensitive(im, "videoDisabled");
    const cJSON *jdis = cJSON_GetObjectItemCaseSensitive(im, "disabled");
    const cJSON *jblk = cJSON_GetObjectItemCaseSensitive(im, "blocked");
    int gated = cJSON_IsTrue(jauth);
    int vdis = cJSON_IsTrue(jvd);
    int off = cJSON_IsTrue(jdis) || cJSON_IsTrue(jblk);
    char abs_img[300] = "";
    if (iu && *iu == '/') snprintf(abs_img, sizeof abs_img, "https://%s%s", t->host, iu);
    else if (iu && strncmp(iu, "http", 4) == 0) snprintf(abs_img, sizeof abs_img, "%s", iu);
    int open_stream = vu && !gated && !vdis && ends_m3u8(vu) &&
                      strncmp(vu, "http", 4) == 0;
    cJSON *v = cJSON_CreateObject();
    double imid;
    if (cw_jn(im, "id", &imid)) cJSON_AddNumberToObject(v, "id", imid);
    else cJSON_AddNumberToObject(v, "id", vi);
    const char *desc = cw_js(im, "description");
    if (!is_na(desc)) cJSON_AddStringToObject(v, "label", desc);
    if (abs_img[0]) cJSON_AddStringToObject(v, "image_url", abs_img);
    if (open_stream) cJSON_AddStringToObject(v, "stream_url", vu);
    cJSON_AddBoolToObject(v, "disabled", off);
    cJSON_AddBoolToObject(v, "video_auth_required", gated);
    cJSON_AddItemToArray(views, v);
    if (vi == 0) {
      snprintf(first_img, sizeof first_img, "%s", abs_img);
      if (open_stream) snprintf(first_stream, sizeof first_stream, "%s", vu);
      first_disabled = off;
      auth_req = gated;
    }
    vi++;
  }

  const char *city = cw_js(rec, "city");
  const char *county = cw_js(rec, "county");
  const char *state = cw_js(rec, "state");
  const char *agency = cw_js(rec, "source");

  cam_kv ex[CW_MAX_EXTRA];
  int ne = 0;
  cw_str(ex, &ne, "url", page);                 /* MUST be first */
  cw_str(ex, &ne, "image_url", first_img);
  cw_str(ex, &ne, "snapshot_url", first_img);
  cw_str(ex, &ne, "stream_url", first_stream);
  if (first_stream[0]) cw_str(ex, &ne, "stream_type", "hls");
  cw_str(ex, &ne, "operator", t->operator_);
  cw_str(ex, &ne, "agency", agency);
  cw_str(ex, &ne, "region", t->region);
  cw_str(ex, &ne, "platform", "ibi511");
  cw_str(ex, &ne, "platform_host", t->host);
  cw_str(ex, &ne, "upstream_id", idbuf);
  cw_str(ex, &ne, "city", is_na(city) ? NULL : city);
  cw_str(ex, &ne, "county", is_na(county) ? NULL : county);
  cw_str(ex, &ne, "state", is_na(state) ? NULL : state);
  cw_num(ex, &ne, "view_count", vi);
  cw_bool(ex, &ne, "image_disabled", first_disabled);
  cw_bool(ex, &ne, "video_auth_required", auth_req);
  cw_str(ex, &ne, "geo_provenance", "operator-wkt");
  cw_str(ex, &ne, "geo_precision", "exact");

  return cw_upsert(ctx, sink, lat, lon, label, "traffic", "world-ibi511",
                   t->cc, ex, ne, rec, views);
}

/* Read one tenant end to end. Returns cameras stored, or -1 when the first
 * page could not be read. */
static int run_tenant(const source_ctx *ctx, intel_sink *sink,
                      const ibi_tenant *t) {
  static const char *const H[] = {
    "X-Requested-With: XMLHttpRequest", "Accept: application/json", NULL };
  idset seen = {0};
  int stored = 0, unplaced = 0, total = -1, pages = 0, short_page = 0;
  long fail_status = 0;
  for (int start = 0; pages < IBI_MAX_PAGES; start += IBI_PAGE, pages++) {
    if (ctx->cancel && *ctx->cancel) break;
    char url[1400];
    ibi_url(url, sizeof url, t->host, start);
    feed_last_json_status_reset();
    cJSON *j = feed_get_json_h(ctx->http, url, H, 30000);
    if (!j) {
      fail_status = feed_last_json_status();
      if (start == 0) {
        char why[96];
        feed_status_describe(fail_status, why, sizeof why);
        cw_tenant_failure(sink, ctx->source_id, t->region, t->host, url,
                          fail_status, why);
        free(seen.ids);
        return -1;
      }
      short_page = start;
      break;
    }
    double tot;
    if (total < 0 && cw_jn(j, "recordsTotal", &tot)) total = (int)tot;
    const cJSON *data = cJSON_GetObjectItemCaseSensitive(j, "data");
    int got = 0;
    const cJSON *rec;
    cJSON_ArrayForEach(rec, data) {
      got++;
      double did;
      if (!cw_jn(rec, "id", &did)) { unplaced++; continue; }
      int id = (int)did;
      if (!idset_add(&seen, id)) continue;
      int r = emit_row(ctx, sink, t, rec, id);
      if (r < 0) unplaced++;
      else stored += r;
    }
    cJSON_Delete(j);
    if (got == 0) break;
    if (total >= 0 && start + IBI_PAGE >= total) break;
  }
  if (short_page || (total > 0 && seen.n < total)) {
    /* rule 2: a short walk is disclosed, never presented as the whole */
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "tenant", t->host);
    cJSON_AddNumberToObject(p, "records_available", total);
    cJSON_AddNumberToObject(p, "records_received", seen.n);
    cJSON_AddNumberToObject(p, "pages_read", pages);
    if (short_page) {
      char why[96];
      feed_status_describe(fail_status, why, sizeof why);
      cJSON_AddNumberToObject(p, "stopped_at_start", short_page);
      cJSON_AddStringToObject(p, "stopped_because", why);
    }
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    char key[200], title[300];
    snprintf(key, sizeof key, "short-walk:%.150s", t->host);
    snprintf(title, sizeof title, "%s: %s walk read %d of %d rows",
             ctx->source_id, t->host, seen.n, total);
    intel_item note = {0};
    note.remote_key = key;
    note.title = title;
    note.lang = "en";
    note.record_type = "collector-truncation-notice";
    note.properties_json = pj ? pj : "{}";
    note.tags_json = "[\"camera\",\"truncation-notice\"]";
    sink->emit(sink, &note);
    free(pj);
  }
  cw_unplaced_notice(sink, ctx->source_id, t->host, seen.n, stored, unplaced,
                     "row carries no parseable WKT point (or no id)");
  fprintf(stderr, "[%s] %s: %d stored of %d rows (recordsTotal %d)\n",
          ctx->source_id, t->host, stored, seen.n, total);
  free(seen.ids);
  return stored;
}

/* Deployments that serve no DataTables list, only the map's icon file
 * (https://<host>/map/mapIcons/Cameras: [{itemId, location:[lat,lon]}]).
 * OSIRIS region south-africa (regions/south-africa.js) reads SANRAL's
 * i-traffic this way. A row carries no name: the name is only in the
 * per-camera tooltip page (/tooltip/Cameras/<itemId>), one request a camera,
 * so that page is the camera's `url` and the label is built from the id
 * (`name_from_id`). The still is /map/Cctv/<itemId>. */
static const ibi_tenant ICON_TENANTS[] = {
  { "www.i-traffic.co.za", "south-africa", "SANRAL", "ZA" },
};
#define N_ICON_TENANTS ((int)(sizeof ICON_TENANTS / sizeof ICON_TENANTS[0]))

static int run_icon_tenant(const source_ctx *ctx, intel_sink *sink,
                           const ibi_tenant *t) {
  char url[300];
  snprintf(url, sizeof url, "https://%s/map/mapIcons/Cameras", t->host);
  feed_last_json_status_reset();
  cJSON *j = feed_get_json(ctx->http, url, 30000);
  if (!cJSON_IsArray(j)) {
    long st = feed_last_json_status();
    char why[96];
    feed_status_describe(st, why, sizeof why);
    cw_tenant_failure(sink, ctx->source_id, t->region, t->host, url, st,
                      j ? "200 but not a JSON array" : why);
    cJSON_Delete(j);
    return -1;
  }
  int returned = 0, stored = 0, unplaced = 0;
  const cJSON *rec;
  cJSON_ArrayForEach(rec, j) {
    returned++;
    const char *iid = cw_js(rec, "itemId");
    const cJSON *loc = cJSON_GetObjectItemCaseSensitive(rec, "location");
    const cJSON *la = cJSON_GetArrayItem(loc, 0);  /* exhaustive-ok: fixed [lat, lon] tuple */
    const cJSON *lo = cJSON_GetArrayItem(loc, 1);
    if (!iid || !*iid || !cJSON_IsNumber(la) || !cJSON_IsNumber(lo) ||
        !cw_ll_ok(la->valuedouble, lo->valuedouble)) { unplaced++; continue; }
    char page[300], img[300], label[200];
    snprintf(page, sizeof page, "https://%s/tooltip/Cameras/%s?lang=en",
             t->host, iid);
    snprintf(img, sizeof img, "https://%s/map/Cctv/%s", t->host, iid);
    const char *title = cw_js(rec, "title");
    int named = title && *title;
    if (named) snprintf(label, sizeof label, "%s", title);
    else snprintf(label, sizeof label, "%s camera %s", t->operator_, iid);
    cJSON *views = cJSON_CreateArray();
    cJSON *v = cJSON_CreateObject();
    cJSON_AddNumberToObject(v, "id", 0);
    cJSON_AddStringToObject(v, "image_url", img);
    cJSON_AddItemToArray(views, v);
    cam_kv ex[CW_MAX_EXTRA];
    int ne = 0;
    cw_str(ex, &ne, "url", page);               /* MUST be first */
    cw_str(ex, &ne, "image_url", img);
    cw_str(ex, &ne, "snapshot_url", img);
    cw_str(ex, &ne, "operator", t->operator_);
    cw_str(ex, &ne, "region", t->region);
    cw_str(ex, &ne, "platform", "ibi511-mapicons");
    cw_str(ex, &ne, "platform_host", t->host);
    cw_str(ex, &ne, "upstream_id", iid);
    cw_bool(ex, &ne, "name_from_id", !named);
    cw_str(ex, &ne, "geo_provenance", "operator-map-icon");
    cw_str(ex, &ne, "geo_precision", "exact");
    stored += cw_upsert(ctx, sink, la->valuedouble, lo->valuedouble, label,
                        "traffic", "world-ibi511", t->cc, ex, ne, rec, views);
  }
  cJSON_Delete(j);
  cw_unplaced_notice(sink, ctx->source_id, t->host, returned, stored, unplaced,
                     "icon carries no itemId or no usable [lat,lon]");
  fprintf(stderr, "[%s] %s: %d stored of %d icons\n", ctx->source_id,
          t->host, stored, returned);
  return stored;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int ok = 0, total = 0;
  for (int i = 0; i < N_TENANTS; i++) {
    if (ctx->cancel && *ctx->cancel) break;
    int n = run_tenant(ctx, sink, &TENANTS[i]);
    if (n >= 0) { ok++; total += n; }
  }
  for (int i = 0; i < N_ICON_TENANTS; i++) {
    if (ctx->cancel && *ctx->cancel) break;
    int n = run_icon_tenant(ctx, sink, &ICON_TENANTS[i]);
    if (n >= 0) { ok++; total += n; }
  }
  fprintf(stderr, "[%s] %d of %d tenants read, %d cameras\n", ctx->source_id,
          ok, N_TENANTS + N_ICON_TENANTS, total);
  return ok ? 0 : -1;
}

static const source_def cam_world_ibi511_def = {
  .id = "cam-world-ibi511", .collector = "camera-discovery",
  .name = "IBI 511 traffic cameras (US states, Canada, South Africa)",
  .update_interval_sec = 1800, .run = run,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "api",
  .url = "https://511.alaska.gov/List/GetData/Cameras",
  .description = "Every traffic camera site published by the IBI 511 "
                 "traveller-information platform's keyless DataTables list "
                 "(/List/GetData/Cameras, 100 rows a page, walked to "
                 "recordsTotal) on 16 deployments: Alaska, Arizona, "
                 "Connecticut, Florida, Georgia, Idaho, Louisiana, Nevada, "
                 "New England (VT/NH/ME), North Carolina, Pennsylvania, Utah, "
                 "Wisconsin, Prince Edward Island, Alberta and Ontario; plus "
                 "SANRAL i-traffic (South Africa) from the same platform's "
                 "map icon file (/map/mapIcons/Cameras). One camera per site "
                 "with every view's still, open HLS streams, and the "
                 "operator's position.",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_world_ibi511_def)
