/* cam_world_qldtraffic.c — QLDTraffic road and flood cameras (Queensland, AU).
 *
 * OSIRIS region 'queensland' (src/app/api/cctv/queensland.ts, MIT): the
 * Queensland Department of Transport and Main Roads publishes two keyless
 * GeoJSON files on one platform, data.qldtraffic.qld.gov.au —
 *   webcameras.geojson   traffic cameras   (137 features, 2026-12-09)
 *   floodcameras.geojson flood cameras     (126 features, 2026-12-09)
 * each a Point in EPSG:7844 (GDA2020; within ~1.5 m of WGS84, so used as is
 * and the datum recorded on the row) with id, description, direction,
 * district, locality, postcode, image_url, image_sourced_from, isCustom,
 * extra_info and the camera's API record URL. One platform, one source: the
 * two files are the two tenants of this source's table; one that does not
 * answer is disclosed in-band (camw_tenant_failed) and only both failing is
 * a failed run.
 *
 * Differences from OSIRIS (rule 2): OSIRIS dropped cameras outside a
 * Queensland box, without an https image, and any whose image HEAD looked
 * stale. Here every camera with a position is emitted with all its fields;
 * freshness is the viewer's business (core/camera_stills.c).
 *
 * Each camera -> camera_upsert(..., "qldtraffic"). */
#include "cam_world.inc"

#define QLD_ID "cam-qldtraffic"

typedef struct { const char *kind; const char *url; const char *type; } qld_tenant;
static const qld_tenant TENANTS[] = {
  { "traffic", "https://data.qldtraffic.qld.gov.au/webcameras.geojson",   "traffic" },
  { "flood",   "https://data.qldtraffic.qld.gov.au/floodcameras.geojson", "flood_monitor" },
};
#define N_TENANTS (int)(sizeof TENANTS / sizeof *TENANTS)

static int run(const source_ctx *ctx, intel_sink *sink) {
  int n = 0, ok = 0;
  for (int t = 0; t < N_TENANTS; t++) {
    const qld_tenant *tn = &TENANTS[t];
    cJSON *doc = feed_get_json(ctx->http, tn->url, 30000);
    cJSON *feats = doc ? cJSON_GetObjectItem(doc, "features") : NULL;
    if (!cJSON_IsArray(feats)) {
      char st[96];
      if (doc) snprintf(st, sizeof st, "an answer with no features array");
      else camw_last_status(st, sizeof st);
      camw_tenant_failed(sink, QLD_ID, tn->kind, tn->url, st);
      cJSON_Delete(doc);
      continue;
    }
    ok++;
    long nogeo = 0; int tn_n = 0;
    cJSON *f;
    cJSON_ArrayForEach(f, feats) {
      cJSON *p = cJSON_GetObjectItem(f, "properties");
      cJSON *g = cJSON_GetObjectItem(f, "geometry");
      cJSON *co = g ? cJSON_GetObjectItem(g, "coordinates") : NULL;
      double lon = NAN, lat = NAN;
      if (cJSON_IsArray(co) && cJSON_GetArraySize(co) >= 2) {
        lon = cJSON_GetArrayItem(co, 0)->valuedouble;
        lat = cJSON_GetArrayItem(co, 1)->valuedouble;
      }
      if (!p || !camw_geo_ok(lat, lon)) { nogeo++; continue; }
      const char *datum = NULL;
      cJSON *crs = g ? cJSON_GetObjectItem(g, "crs") : NULL;
      cJSON *crsp = crs ? cJSON_GetObjectItem(crs, "properties") : NULL;
      if (crsp) datum = jo_sv(crsp, "name");

      char idb[32]; idb[0] = 0;
      cJSON *idv = cJSON_GetObjectItem(p, "id");
      if (cJSON_IsNumber(idv)) snprintf(idb, sizeof idb, "%s-%.0f", tn->kind, idv->valuedouble);
      else if (cJSON_IsString(idv)) snprintf(idb, sizeof idb, "%s-%s", tn->kind, idv->valuestring);

      const char *desc = jo_sv(p, "description");
      char name[256];
      if (desc && *desc) snprintf(name, sizeof name, "%s", desc);
      else snprintf(name, sizeof name, "QLDTraffic %s camera %s", tn->kind, idb);

      cJSON *ic = cJSON_GetObjectItem(p, "isCustom");
      cam_kv more[12];
      int m = 0;
      memset(more, 0, sizeof more);
      more[m].k = "camera_kind";        more[m].sv = tn->kind; m++;
      more[m].k = "api_url";            more[m].sv = jo_sv(p, "url"); m++;
      more[m].k = "description";        more[m].sv = desc; m++;
      more[m].k = "direction";          more[m].sv = jo_sv(p, "direction"); m++;
      more[m].k = "district";           more[m].sv = jo_sv(p, "district"); m++;
      more[m].k = "locality";           more[m].sv = jo_sv(p, "locality"); m++;
      more[m].k = "postcode";           more[m].sv = jo_sv(p, "postcode"); m++;
      more[m].k = "image_sourced_from"; more[m].sv = jo_sv(p, "image_sourced_from"); m++;
      more[m].k = "extra_info";         more[m].sv = jo_sv(p, "extra_info"); m++;
      more[m].k = "datum"; more[m].sv = datum; m++;
      if (cJSON_IsBool(ic)) {
        more[m].k = "is_custom"; more[m].is_bool = 1; more[m].bv = cJSON_IsTrue(ic); m++;
      }
      camw_cam c = {
        .lat = lat, .lon = lon, .name = name, .camera_type = tn->type,
        .country = "AU",
        .image_url = jo_sv(p, "image_url"),
        .operator_ = "Queensland Department of Transport and Main Roads (QLDTraffic)",
        .region = "queensland", .camera_id = idb,
        .geo_provenance = "operator-published",
        .geo_precision = "exact",
        .more = more, .nmore = m,
      };
      if (camw_upsert(ctx, sink, "qldtraffic", &c) >= 0) { n++; tn_n++; }
    }
    camw_skipped(sink, QLD_ID, tn->url, tn_n, nogeo,
                 "cameras the file lists without a usable Point");
    cJSON_Delete(doc);
  }
  fprintf(stderr, "[%s] upserted %d cameras from %d/%d files\n", QLD_ID, n, ok,
          N_TENANTS);
  return ok ? 0 : -1;
}

static const source_def cam_world_qldtraffic_def = {
  .id = QLD_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: QLDTraffic road and flood cameras (Queensland)",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 1800, .run = run,
  .url = "https://data.qldtraffic.qld.gov.au/webcameras.geojson",
  .description = "Queensland TMR's traffic cameras and flood cameras "
                 "(webcameras.geojson + floodcameras.geojson): per-camera "
                 "coordinates, description, direction, district, locality and "
                 "still image URL.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_qldtraffic_def)
