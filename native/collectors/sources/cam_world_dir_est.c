/* cam_world_dir_est.c — DIR Est national-road webcams (France).
 *
 * OSIRIS region 'france', DIR Est part (src/app/api/cctv/france.ts, MIT).
 * The operator's map page declares its cameras inline:
 *
 *   var liens= [ {nom:"Amblans",x :6.43527,y:47.684723,
 *                 add:"chargerFenetreModale(1)",etat:1}, … ]
 *
 * (35 on 2026-12-09, all etat:1). /lastimg/<id> always answers the newest
 * frame. OSIRIS dropped etat:0 (a camera the DIR has switched off); here it
 * is emitted with `active`=false (rule 2).
 *
 * Each camera -> camera_upsert(..., "dir_est"). */
#include "cam_world.inc"

#define DE_ID   "cam-dir-est"
#define DE_BASE "https://webcam.dir-est.fr"

static int run(const source_ctx *ctx, intel_sink *sink) {
  char *html = feed_get_text(ctx->http, DE_BASE "/", 30000);
  if (!html) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] fetch failed: %s\n", DE_ID, st);
    return -1;
  }
  int n = 0, objs = 0; long nogeo = 0;
  for (const char *p = html; (p = strstr(p, "{nom:\"")) != NULL; ) {
    const char *end = strchr(p, '}');
    if (!end) break;
    objs++;
    char nom[200] = "", id[16] = "";
    const char *s = p + 6, *e = memchr(s, '"', (size_t)(end - s));
    if (e) snprintf(nom, sizeof nom, "%.*s", (int)(e - s), s);
    double x = NAN, y = NAN; int etat = -1;
    const char *q;
    if ((q = strstr(p, "x :")) && q < end) x = strtod(q + 3, NULL);
    else if ((q = strstr(p, "x:")) && q < end) x = strtod(q + 2, NULL);
    if ((q = strstr(p, ",y:")) && q < end) y = strtod(q + 3, NULL);
    else if ((q = strstr(p, "y :")) && q < end) y = strtod(q + 3, NULL);
    if ((q = strstr(p, "chargerFenetreModale(")) && q < end)
      snprintf(id, sizeof id, "%ld", strtol(q + 21, NULL, 10));
    if ((q = strstr(p, "etat:")) && q < end) etat = (int)strtol(q + 5, NULL, 10);
    if (!camw_geo_ok(y, x) || !id[0]) { nogeo++; p = end; continue; }
    char img[96];
    snprintf(img, sizeof img, "%s/lastimg/%s", DE_BASE, id);
    cam_kv more[2] = {
      { .k = "active", .is_bool = etat >= 0, .bv = etat == 1,
        .is_null = etat < 0 },
      { .k = "etat", .is_num = etat >= 0, .nv = etat, .is_null = etat < 0 },
    };
    camw_cam c = {
      .lat = y, .lon = x, .name = nom[0] ? nom : "DIR Est webcam",
      .camera_type = "traffic", .country = "FR", .url = NULL, .image_url = img,
      .operator_ = "DIR Est", .region = "france", .camera_id = id,
      .geo_provenance = "operator-published", .geo_precision = "exact",
      .more = more, .nmore = 2,
    };
    if (camw_upsert(ctx, sink, "dir_est", &c) >= 0) n++;
    p = end;
  }
  free(html);
  if (objs == 0) {
    fprintf(stderr, "[%s] the page carried no camera array — not the map "
                    "page; reporting a failed fetch\n", DE_ID);
    return -1;
  }
  camw_skipped(sink, DE_ID, DE_BASE, n, nogeo, "cameras without a usable position or id");
  fprintf(stderr, "[%s] upserted %d cameras\n", DE_ID, n);
  return 0;
}

static const source_def cam_world_dir_est_def = {
  .id = DE_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: DIR Est national-road webcams (France)",
  .layer = "cameras", .category = "infrastructure", .type = "scraped",
  .update_interval_sec = 3600, .run = run,
  .url = DE_BASE "/",
  .description = "DIR Est webcams on the national roads of Lorraine, Alsace and "
                 "Franche-Comté: per-camera position, name, state and the "
                 "newest-frame URL.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_dir_est_def)
