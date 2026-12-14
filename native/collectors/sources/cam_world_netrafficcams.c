/* cam_world_netrafficcams.c — North East England traffic cameras (Tyne and
 * Wear UTMC's netrafficcams.co.uk).
 *
 * OSIRIS region 'northeast-england' (src/app/api/cctv/northeast.ts, MIT).
 * The site is Drupal and publishes no JSON API, so two of its own pages are
 * read, exactly as OSIRIS did:
 *   /map                               the Leaflet map; its
 *                                      drupal-settings-json <script> carries
 *                                      every camera as a feature with lat,
 *                                      lon, entity_id (the node id) and a
 *                                      tooltip title (378, 2026-12-09)
 *   /all-cameras?items_per_page=All    the list; each camera's node link
 *                                      wraps its current still,
 *                                      /sites/default/files/images/cameras/
 *                                      <file>.jpg (370, 2026-12-09)
 * joined on the node id. The camera's page is /node/<id>.
 *
 * Differences from OSIRIS (rule 2): OSIRIS dropped cameras whose still is
 * another owner's (VAISALACCTV*, METCCTV*), the Tyne Tunnel cameras, points
 * outside a box, map points with no still, and stills it judged stale. Here
 * every map point is emitted; one without a still in the list keeps its page
 * link and simply has no image_url, and the still's file name is kept
 * (`image_file`) so the owner prefix stays readable.
 *
 * The list page failing alone is disclosed in-band (the cameras still have
 * their positions and pages); the map page failing is a failed run.
 *
 * Each camera -> camera_upsert(..., "netrafficcams"). */
#include "cam_world.inc"
#include "lib/htmlparse.h"

#define NE_SITE "https://www.netrafficcams.co.uk"
#define NE_MAP  NE_SITE "/map"
#define NE_LIST NE_SITE "/all-cameras?items_per_page=All"
#define NE_ID   "cam-netrafficcams"

typedef struct { char node[16]; char path[200]; } ne_pic;

/* Every <a href="/node/<id>"><img … src="/sites/default/files/images/cameras/<f>.jpg…" */
static int list_pictures(const char *html, ne_pic **out) {
  int n = 0, cap = 0;
  ne_pic *v = NULL;
  const char *p = html;
  while ((p = strstr(p, "<a href=\"/node/")) != NULL) {
    p += 15;
    const char *q = p;
    while (*q >= '0' && *q <= '9') q++;
    if (q == p || q - p >= 16 || strncmp(q, "\"><img", 6) != 0) continue;
    const char *tagend = strchr(q, '>');
    const char *src = strstr(q, " src=\"");
    if (!tagend || !src) continue;
    tagend = strchr(q + 6, '>');
    if (!tagend || src > tagend) continue;
    src += 6;
    if (strncmp(src, "/sites/default/files/images/cameras/", 36) != 0) continue;
    const char *se = src;
    while (*se && *se != '"' && *se != '?') se++;
    if ((size_t)(se - src) >= sizeof v[0].path) continue;
    if (n == cap) {
      cap = cap ? cap * 2 : 256;
      ne_pic *nv = realloc(v, (size_t)cap * sizeof *v);
      if (!nv) break;
      v = nv;
    }
    memcpy(v[n].node, p, (size_t)(q - p)); v[n].node[q - p] = 0;
    memcpy(v[n].path, src, (size_t)(se - src)); v[n].path[se - src] = 0;
    n++;
    p = se;
  }
  *out = v;
  return n;
}

static cJSON *map_settings(const char *html) {
  const char *k = strstr(html, "data-drupal-selector=\"drupal-settings-json\">");
  if (!k) return NULL;
  k = strchr(k, '>') + 1;
  const char *e = strstr(k, "</script>");
  if (!e) return NULL;
  return cJSON_ParseWithLength(k, (size_t)(e - k));
}

static double num_or_str(cJSON *o, const char *key) {
  cJSON *v = cJSON_GetObjectItem(o, key);
  if (cJSON_IsNumber(v)) return v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring[0]) {
    char *end; double d = strtod(v->valuestring, &end);
    if (end != v->valuestring) return d;
  }
  return NAN;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  char *map = feed_get_text(ctx->http, NE_MAP, 40000);
  cJSON *set = map ? map_settings(map) : NULL;
  cJSON *leaf = set ? cJSON_GetObjectItem(set, "leaflet") : NULL;
  if (!cJSON_IsObject(leaf)) {
    char st[96];
    if (map) snprintf(st, sizeof st, "a page with no Leaflet settings");
    else camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] map page failed: %s\n", NE_ID, st);
    cJSON_Delete(set); free(map);
    return -1;
  }
  ne_pic *pics = NULL;
  int npics = 0;
  char *list = feed_get_text(ctx->http, NE_LIST, 40000);
  if (list) npics = list_pictures(list, &pics);
  else {
    char st[96]; camw_last_status(st, sizeof st);
    camw_tenant_failed(sink, NE_ID, "camera-list", NE_LIST, st);
  }

  int n = 0; long nogeo = 0;
  cJSON *mp;
  cJSON_ArrayForEach(mp, leaf) {
    cJSON *feats = cJSON_GetObjectItem(mp, "features"), *f;
    cJSON_ArrayForEach(f, feats) {
      double lat = num_or_str(f, "lat"), lon = num_or_str(f, "lon");
      if (!camw_geo_ok(lat, lon)) { nogeo++; continue; }
      char node[32]; node[0] = 0;
      cJSON *ev = cJSON_GetObjectItem(f, "entity_id");
      if (cJSON_IsString(ev)) snprintf(node, sizeof node, "%s", ev->valuestring);
      else if (cJSON_IsNumber(ev)) snprintf(node, sizeof node, "%.0f", ev->valuedouble);
      cJSON *tt = cJSON_GetObjectItem(f, "tooltip");
      const char *title = tt ? jo_sv(tt, "value") : NULL;
      char *tclean = title ? html_strip(title) : NULL;
      char name[256];
      if (tclean && *tclean) snprintf(name, sizeof name, "%s", tclean);
      else snprintf(name, sizeof name, "North East camera %s", node);
      char page[96]; page[0] = 0;
      if (node[0]) snprintf(page, sizeof page, NE_SITE "/node/%s", node);
      const char *pic = NULL;
      for (int i = 0; node[0] && i < npics; i++)
        if (strcmp(pics[i].node, node) == 0) { pic = pics[i].path; break; }
      char img[320]; img[0] = 0;
      if (pic) snprintf(img, sizeof img, NE_SITE "%s", pic);
      const char *file = pic ? strrchr(pic, '/') + 1 : NULL;
      cam_kv more[1] = { { .k = "image_file", .sv = file } };
      camw_cam c = {
        .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
        .country = "GB",
        .url = page[0] ? page : NULL,
        .image_url = img[0] ? img : NULL,
        .operator_ = "Tyne and Wear UTMC (North East Traffic Cameras)",
        .region = "northeast-england", .camera_id = node,
        .geo_provenance = "operator-published", .geo_precision = "exact",
        .more = more, .nmore = 1,
      };
      if (camw_upsert(ctx, sink, "netrafficcams", &c) >= 0) n++;
      free(tclean);
    }
  }
  camw_skipped(sink, NE_ID, NE_MAP, n, nogeo,
               "map points without a usable latitude/longitude");
  free(pics); free(list); cJSON_Delete(set); free(map);
  fprintf(stderr, "[%s] upserted %d cameras (%d stills listed)\n", NE_ID, n,
          npics);
  return 0;
}

static const source_def cam_world_netrafficcams_def = {
  .id = NE_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: North East England traffic cameras (Tyne and Wear UTMC)",
  .layer = "cameras", .category = "infrastructure", .type = "scraped",
  .update_interval_sec = 3600, .run = run,
  .url = NE_MAP,
  .description = "North East England traffic cameras from netrafficcams.co.uk: "
                 "per-camera coordinates and title from the site's map, the "
                 "current still from its camera list, and the camera's page.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_netrafficcams_def)
