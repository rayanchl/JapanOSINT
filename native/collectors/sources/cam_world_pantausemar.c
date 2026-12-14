/* cam_world_pantausemar.c — Pantau Semar, Semarang city CCTV (Indonesia).
 *
 * OSIRIS region 'semarang' (src/app/api/cctv/semarang.ts, MIT). The city's
 * public CCTV portal https://pantausemar.semarangkota.go.id/ embeds its whole
 * register in the page as `var cctvs = [...];` — one object per site
 * (cctv_id, owner_name, lat, lng) with `links[]`, one per camera at the site
 * (id, name, owner_name, url = the HLS playlist on livepantau.semarangkota.
 * go.id, status, is_preview). Measured 2026-12-09: 68 sites, 76 links, all
 * on livepantau.
 *
 * Differences from OSIRIS (rule 2): OSIRIS kept only links whose URL matched
 * its livepantau pattern, inside a Semarang box, and then only those whose
 * playlist was playing at that moment; here every link is emitted with its
 * own status, and a site with no link is emitted as a camera position with
 * no stream. Nothing is probed per camera.
 *
 * Each camera -> camera_upsert(..., "semarang_pantausemar"). */
#include "cam_world.inc"

#define SEM_URL "https://pantausemar.semarangkota.go.id/"
#define SEM_ID  "cam-semarang-pantausemar"

static double numval(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  if (cJSON_IsNumber(v)) return v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring[0]) {
    char *end; double d = strtod(v->valuestring, &end);
    if (end != v->valuestring) return d;
  }
  return NAN;
}

static void numstr(const cJSON *o, const char *k, char *out, size_t cap) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  if (cJSON_IsNumber(v)) snprintf(out, cap, "%.0f", v->valuedouble);
  else if (cJSON_IsString(v)) snprintf(out, cap, "%s", v->valuestring);
  else out[0] = 0;
}

static int emit_one(const source_ctx *ctx, intel_sink *sink, double lat,
                    double lon, const cJSON *site, const cJSON *link) {
  char site_id[32], link_id[32], status[16], prev[16];
  numstr(site, "cctv_id", site_id, sizeof site_id);
  if (link) {
    numstr(link, "id", link_id, sizeof link_id);
    numstr(link, "status", status, sizeof status);
    numstr(link, "is_preview", prev, sizeof prev);
  } else { link_id[0] = status[0] = prev[0] = 0; }
  const char *lname = link ? jo_sv(link, "name") : NULL;
  const char *sname = jo_sv(site, "owner_name");
  const char *url = link ? jo_sv(link, "url") : NULL;
  const char *owner = link ? jo_sv(link, "owner_name") : NULL;
  char name[256];
  snprintf(name, sizeof name, "%s",
           (lname && *lname) ? lname : (sname && *sname) ? sname
                                                         : "Semarang camera");
  cam_kv more[5] = {
    { .k = "site_id", .sv = site_id[0] ? site_id : NULL },
    { .k = "site_name", .sv = sname },
    { .k = "link_status", .sv = status[0] ? status : NULL },
    { .k = "is_preview", .sv = prev[0] ? prev : NULL },
    { .k = "stream_listed", .sv = link ? "yes" : "no link at this site" },
  };
  camw_cam c = {
    .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
    .country = "ID", .url = url, .stream_url = url,
    .operator_ = (owner && *owner) ? owner : "Pemerintah Kota Semarang",
    .region = "semarang", .camera_id = link_id[0] ? link_id : NULL,
    .geo_provenance = "operator-published", .geo_precision = "exact",
    .more = more, .nmore = 5,
  };
  return camw_upsert(ctx, sink, "semarang_pantausemar", &c);
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  char *html = feed_get_text(ctx->http, SEM_URL, 45000);
  if (!html) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] fetch failed: %s\n", SEM_ID, st);
    return -1;
  }
  const char *p = strstr(html, "var cctvs");
  if (p) p = strchr(p, '[');
  cJSON *arr = p ? cJSON_ParseWithOpts(p, NULL, 0) : NULL;
  if (!cJSON_IsArray(arr)) {
    /* A 200 page without the register is a failed fetch, not an empty city. */
    fprintf(stderr, "[%s] the page carried no `var cctvs` register\n", SEM_ID);
    cJSON_Delete(arr);
    free(html);
    return -1;
  }
  int n = 0; long nogeo = 0;
  const cJSON *site;
  cJSON_ArrayForEach(site, arr) {
    double lat = numval(site, "lat"), lon = numval(site, "lng");
    const cJSON *links = cJSON_GetObjectItem(site, "links");
    int nl = cJSON_IsArray(links) ? cJSON_GetArraySize(links) : 0;
    if (!camw_geo_ok(lat, lon)) { nogeo += nl ? nl : 1; continue; }
    if (nl == 0) { if (emit_one(ctx, sink, lat, lon, site, NULL) >= 0) n++; continue; }
    const cJSON *l;
    cJSON_ArrayForEach(l, links)
      if (emit_one(ctx, sink, lat, lon, site, l) >= 0) n++;
  }
  camw_skipped(sink, SEM_ID, SEM_URL, n, nogeo,
               "register sites without lat/lng");
  cJSON_Delete(arr);
  free(html);
  fprintf(stderr, "[%s] upserted %d cameras (%ld without position)\n",
          SEM_ID, n, nogeo);
  return 0;
}

static const source_def cam_world_pantausemar_def = {
  .id = SEM_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: Pantau Semar, Semarang city CCTV (ID)",
  .layer = "cameras", .category = "infrastructure", .type = "scraped",
  .update_interval_sec = 7200, .run = run,
  .url = SEM_URL,
  .description = "Semarang city government's public CCTV register (Pantau "
                 "Semar): per-site position and owner, and each camera's HLS "
                 "live stream with its listed status.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_pantausemar_def)
