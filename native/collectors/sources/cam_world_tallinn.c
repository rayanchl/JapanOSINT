/* cam_world_tallinn.c — City of Tallinn traffic and Park&Ride cameras.
 *
 * OSIRIS region 'tallinn' (src/app/api/cctv/tallinn.ts, MIT): the city's own
 * ArcGIS MapServer "transport_ja_parkimine", keyless, two camera layers —
 *   1  Liikluskaamera                  (traffic cameras, 239 on 2026-12-09)
 *   3  Pargi ja reisi parkla kaamerad   (Park&Ride cameras, 22)
 * Each feature carries the camera's own position, a name and `www`, the
 * camera's own page on ristmikud.tallinn.ee (…/cams?cam=camNNN…). The city
 * serves each camera's newest frame at https://ristmikud.tallinn.ee/last/
 * camNNN.jpg (the URL OSIRIS used), derived here from that NNN.
 *
 * One source, two layers of ONE service (rule 5). Each layer is walked with
 * resultOffset/resultRecordCount (supportsPagination=true, maxRecordCount
 * 2000) until exceededTransferLimit stops. One layer failing is disclosed
 * in-band; both failing is a failed run.
 *
 * Differences from OSIRIS (rule 2): no bbox filter, no "current frame only"
 * check, and a feature whose `www` is not a ristmikud camera page is still
 * emitted (linked to whatever `www` says, with no still).
 *
 * Each camera -> camera_upsert(..., "tallinn"). */
#include "cam_world.inc"

#define TL_ID   "cam-tallinn"
#define TL_SVC  "https://gis.tallinn.ee/arcgis/rest/services/veebikaart/transport_ja_parkimine/MapServer"
#define TL_PAGE 1000

static const struct { int layer; const char *label; const char *type; } TL_LAYERS[] = {
  { 1, "Liikluskaamera (traffic cameras)", "traffic" },
  { 3, "Pargi ja reisi parkla kaamerad (Park&Ride cameras)", "parking" },
};
#define TL_NLAYERS ((int)(sizeof TL_LAYERS / sizeof *TL_LAYERS))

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

/* "…?cam=cam224&…" -> "224"; 0 when the page is not a ristmikud camera. */
static int cam_number(const char *www, char *out, size_t cap) {
  out[0] = 0;
  if (!www || !strstr(www, "ristmikud.tallinn.ee/")) return 0;
  const char *p = strstr(www, "cam=cam");
  if (!p) return 0;
  p += 7;
  size_t k = 0;
  while (p[k] >= '0' && p[k] <= '9' && k + 1 < cap && k < 6) { out[k] = p[k]; k++; }
  out[k] = 0;
  return k > 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int n = 0, ok_layers = 0; long nogeo = 0;
  for (int L = 0; L < TL_NLAYERS; L++) {
    char layer_url[256];
    snprintf(layer_url, sizeof layer_url, "%s/%d/query", TL_SVC, TL_LAYERS[L].layer);
    int pages = 0, failed = 0;
    for (long off = 0;; off += TL_PAGE) {
      char url[512];
      snprintf(url, sizeof url,
               "%s?where=1%%3D1&outFields=*&outSR=4326&orderByFields=objectid"
               "&resultOffset=%ld&resultRecordCount=%d&f=json",
               layer_url, off, TL_PAGE);
      cJSON *doc = feed_get_json(ctx->http, url, 30000);
      cJSON *feats = doc ? cJSON_GetObjectItem(doc, "features") : NULL;
      if (!cJSON_IsArray(feats)) {
        char st[96]; camw_last_status(st, sizeof st);
        cJSON_Delete(doc);
        if (pages == 0) { camw_tenant_failed(sink, TL_ID, TL_LAYERS[L].label, layer_url, st); failed = 1; }
        else jo_truncation_notice(sink, TL_ID, layer_url, n, -1,
                                  "a later page of a camera layer did not answer",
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
        const char *nm = jo_sv(a, "name"), *www = jo_sv(a, "www");
        double oid = 0; jo_num(a, "objectid", &oid);
        char num[16], idb[32], img[128] = "", name[300];
        if (cam_number(www, num, sizeof num)) {
          snprintf(idb, sizeof idb, "cam%s", num);
          snprintf(img, sizeof img, "https://ristmikud.tallinn.ee/last/cam%s.jpg", num);
        } else {
          snprintf(idb, sizeof idb, "objectid-%.0f", oid);
        }
        if (nm && *nm) snprintf(name, sizeof name, "%s", nm);
        else snprintf(name, sizeof name, "Tallinn camera %s", idb);
        cam_kv more[16];
        int nmr = attrs_kv(a, more, 15);
        memset(&more[nmr], 0, sizeof more[nmr]);
        more[nmr].k = "layer"; more[nmr].sv = TL_LAYERS[L].label; nmr++;
        camw_cam c = {
          .lat = lat, .lon = lon, .name = name, .camera_type = TL_LAYERS[L].type,
          .country = "EE", .url = (www && *www) ? www : NULL,
          .image_url = img[0] ? img : NULL,
          .operator_ = "City of Tallinn (Tallinna Linnavalitsus)",
          .region = "tallinn", .camera_id = idb,
          .geo_provenance = "operator-published", .geo_precision = "exact",
          .more = more, .nmore = nmr,
        };
        if (camw_upsert(ctx, sink, "tallinn", &c) >= 0) n++;
      }
      cJSON *ex = cJSON_GetObjectItem(doc, "exceededTransferLimit");
      int more_pages = cJSON_IsTrue(ex) && got > 0;
      cJSON_Delete(doc);
      if (!more_pages) break;
    }
    if (!failed) ok_layers++;
  }
  if (ok_layers == 0) return -1;
  camw_skipped(sink, TL_ID, TL_SVC, n, nogeo, "cameras listed without a geometry");
  fprintf(stderr, "[%s] upserted %d cameras from %d/%d layers, %ld without "
                  "position\n", TL_ID, n, ok_layers, TL_NLAYERS, nogeo);
  return 0;
}

static const source_def cam_world_tallinn_def = {
  .id = TL_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: City of Tallinn traffic and Park&Ride cameras",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 3600, .run = run,
  .url = TL_SVC "/1/query",
  .description = "Tallinn's traffic-camera and Park&Ride-camera layers from the "
                 "city GIS: per-camera position, name, the camera's own page on "
                 "ristmikud.tallinn.ee and its latest-frame URL.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_tallinn_def)
