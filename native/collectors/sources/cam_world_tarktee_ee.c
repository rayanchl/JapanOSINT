/* cam_world_tarktee_ee.c — Transpordiamet road cameras (Estonia, Tark Tee).
 *
 * OSIRIS region 'estonia' (src/app/api/cctv/estonia.ts, MIT): the Estonian
 * Transport Administration's road-camera layer on its own ArcGIS MapServer,
 * keyless. Each feature is one camera with its own position, the latest
 * frame's relative path (`image_path`, served under
 * https://www.tarktee.ee/images/) and the paired road-weather reading.
 *
 * Endpoint: .../tarktee/rest/services/tram/road_cameras/MapServer/0/query —
 * supportsPagination=true, maxRecordCount=1000 (measured 2026-12-09, 181
 * features). Walked with resultOffset/resultRecordCount ordered by objectid
 * until the server stops saying exceededTransferLimit, so a larger layer is
 * read whole.
 *
 * Differences from OSIRIS (rule 2): OSIRIS dropped cameras outside an
 * Estonia bbox, cameras whose frame was over 3 h old and paths not matching
 * its pattern; here every camera with a position is emitted with its
 * image_time, and a camera without one is counted in-band. All attributes
 * (weather station, air/road temperature, road status) are kept.
 *
 * Each camera -> camera_upsert(..., "tarktee_ee"). */
#include "cam_world.inc"

#define EE_ID    "cam-tarktee-ee"
#define EE_LAYER "https://www.tarktee.ee/tarktee/rest/services/tram/road_cameras/MapServer/0/query"
#define EE_IMG   "https://www.tarktee.ee/images/"
#define EE_PAGE  1000

/* Every attribute as an extra, in the upstream's order. Strings point into
 * the cJSON tree, which outlives the upsert. */
static int attrs_kv(cJSON *a, cam_kv *out, int cap) {
  int n = 0;
  for (cJSON *m = a ? a->child : NULL; m && n < cap; m = m->next) {
    if (!m->string) continue;
    memset(&out[n], 0, sizeof out[n]);
    out[n].k = m->string;
    if (cJSON_IsNumber(m)) { out[n].is_num = 1; out[n].nv = m->valuedouble; }
    else if (cJSON_IsString(m)) out[n].sv = m->valuestring;
    else if (cJSON_IsBool(m)) { out[n].is_bool = 1; out[n].bv = cJSON_IsTrue(m); }
    else out[n].is_null = 1;
    n++;
  }
  return n;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int n = 0, pages = 0; long nogeo = 0;
  for (long off = 0;; off += EE_PAGE) {
    char url[512];
    snprintf(url, sizeof url,
             "%s?where=1%%3D1&outFields=*&outSR=4326&orderByFields=objectid"
             "&resultOffset=%ld&resultRecordCount=%d&f=json",
             EE_LAYER, off, EE_PAGE);
    cJSON *doc = feed_get_json(ctx->http, url, 30000);
    cJSON *feats = doc ? cJSON_GetObjectItem(doc, "features") : NULL;
    if (!cJSON_IsArray(feats)) {
      char st[96]; camw_last_status(st, sizeof st);
      fprintf(stderr, "[%s] page at offset %ld failed: %s\n", EE_ID, off, st);
      cJSON_Delete(doc);
      if (pages == 0) return -1;
      jo_truncation_notice(sink, EE_ID, EE_LAYER, n, -1,
                           "a later page of the camera layer did not answer",
                           "re-run; the walk restarts from offset 0");
      break;
    }
    pages++;
    int got = 0;
    cJSON *f;
    cJSON_ArrayForEach(f, feats) {
      got++;
      cJSON *a = cJSON_GetObjectItem(f, "attributes");
      cJSON *g = cJSON_GetObjectItem(f, "geometry");
      double lat = NAN, lon = NAN;
      jo_num(g, "y", &lat); jo_num(g, "x", &lon);
      if (!camw_geo_ok(lat, lon)) { nogeo++; continue; }
      const char *site = jo_sv(a, "site_name");
      const char *path = jo_sv(a, "image_path");
      double oid = 0; jo_num(a, "objectid", &oid);
      /* The camera number is the folder of its frames: "94/94_<stamp>.jpg". */
      char camno[32] = "";
      if (path) {
        size_t k = 0;
        while (path[k] && path[k] != '/' && k + 1 < sizeof camno) {
          camno[k] = path[k]; k++;
        }
        camno[k] = 0;
        if (path[k] != '/') camno[0] = 0;
      }
      char idb[40];
      if (camno[0]) snprintf(idb, sizeof idb, "%s", camno);
      else snprintf(idb, sizeof idb, "objectid-%.0f", oid);
      char img[512] = "";
      if (path && *path) snprintf(img, sizeof img, "%s%s", EE_IMG, path);
      char name[256];
      if (site && *site) snprintf(name, sizeof name, "%s road camera %s", site, idb);
      else snprintf(name, sizeof name, "Tark Tee road camera %s", idb);
      cam_kv more[25];
      int nm = attrs_kv(a, more, 24);
      /* The frame path carries its capture time ("94/94_202612091711.jpg"),
       * so it cannot be the camera's link: the uid would change every run.
       * Two cameras can share one position (Haljala 1 and 2), so neither the
       * operator's map URL nor the point alone tells them apart. No `url`
       * then: the uid hangs off the name, which carries the camera number,
       * and the newest frame is published as image_url. */
      memset(&more[nm], 0, sizeof more[nm]);
      more[nm].k = "image_url"; more[nm].sv = img[0] ? img : NULL; nm++;
      camw_cam c = {
        .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
        .country = "EE", .url = NULL, .image_url = NULL,
        .operator_ = "Transpordiamet (Estonian Transport Administration)",
        .region = "estonia", .camera_id = idb,
        .geo_provenance = "operator-published", .geo_precision = "exact",
        .more = more, .nmore = nm,
      };
      if (camw_upsert(ctx, sink, "tarktee_ee", &c) >= 0) n++;
    }
    cJSON *ex = cJSON_GetObjectItem(doc, "exceededTransferLimit");
    int more_pages = cJSON_IsTrue(ex) && got > 0;
    cJSON_Delete(doc);
    if (!more_pages) break;
  }
  camw_skipped(sink, EE_ID, EE_LAYER, n, nogeo,
               "cameras the layer lists without a geometry");
  fprintf(stderr, "[%s] upserted %d cameras over %d page(s), %ld without "
                  "position\n", EE_ID, n, pages, nogeo);
  return 0;
}

static const source_def cam_world_tarktee_ee_def = {
  .id = EE_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: Transpordiamet road cameras (Estonia, Tark Tee)",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 1800, .run = run,
  .url = EE_LAYER,
  .description = "Estonian Transport Administration road cameras from the Tark "
                 "Tee ArcGIS layer: per-camera position, latest frame URL and "
                 "time, and the paired road-weather reading (air/road "
                 "temperature, road status).",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_tarktee_ee_def)
