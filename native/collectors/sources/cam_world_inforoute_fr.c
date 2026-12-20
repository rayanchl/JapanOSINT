/* cam_world_inforoute_fr.c — the "Inforoute" département road-info platform
 * (France): ONE platform, many tenants (rule 5), one source.
 *
 * OSIRIS region 'france', Inforoute part (src/app/api/cctv/inforoute.ts,
 * MIT). Every département site on this platform (Lacroix "mod_turbolead")
 * answers the same keyless call:
 *
 *   POST https://<host>/mod_turbolead/mod/inforoute/index.php   action=383
 *   -> GeoJSON FeatureCollection, one Point per webcam with id_webcam, titre,
 *      type_media (IMAGE | VIDEO | DEFILEMENT_IMAGE), config (local |
 *      animation | urlfixe | dirmc), actif, url_dossier, url_distant, source.
 *
 * Tenants: the five OSIRIS used, plus every www.inforouteNN.fr that answered
 * action=383 with webcams when all metropolitan département numbers were
 * tried on 2026-12-09 (04 12 15 25 30 39 43 48 74 81). These also answered,
 * with an EMPTY collection, and are not listed (no cameras to read):
 * 01 09 14 18 23 27 28 29 31 36 42 47 54 66 69 76 90.
 *
 * Where the frame is. `url_distant` (configs animation / urlfixe) is the
 * camera's stream or still as published: a `.cgi` path is an MJPEG stream,
 * anything else a still. For `local` cameras the frame is a fixed file in
 * `url_dossier`; the file name differs per tenant and is known only where it
 * was measured (OSIRIS, re-checked 2026-12-09 with a ranged GET answering
 * 206): 06 snap5.jpg (newest of five), 67 lastimage.jpeg, 21 lastimage.mp4,
 * 11 last_image.jpeg. For the other tenants (and `dirmc`, the DIR Massif
 * Central cameras several tenants share) the platform resolves the file per
 * request through url_script, which answered {"result":"NOK"} to us; those
 * cameras are emitted with their folder (`media_folder`) and no still —
 * never a guessed file name.
 *
 * Never discard: inactive cameras (actif "0") are emitted with that flag;
 * OSIRIS dropped them and probed liveness. The platform's `host`, `username`,
 * `password` and `port` properties (empty on every tenant measured) are NOT
 * copied: they are the encoder's connection settings, and if one were ever
 * filled it would be a credential, which the tree never stores.
 *
 * A camera several tenants list (the shared DIR Massif Central set) has the
 * same position and folder everywhere, so camera_upsert merges it into one
 * row. A tenant that does not answer is disclosed in-band; all failing is a
 * failed run.
 *
 * Each camera -> camera_upsert(..., "inforoute_fr"). */
#include "cam_world.inc"

#define IR_ID   "cam-inforoute-fr"
#define IR_PATH "/mod_turbolead/mod/inforoute/index.php"

typedef struct {
  const char *host, *dept;
  const char *f_image, *f_video, *f_defil;   /* known `local` frame files */
} ir_tenant;

static const ir_tenant IR_TENANTS[] = {
  { "www.inforoutes06.fr", "Alpes-Maritimes",        NULL, NULL, "snap5.jpg" },
  { "inforoute.alsace.eu", "Alsace (Bas-Rhin/Haut-Rhin)", "lastimage.jpeg", NULL, NULL },
  { "www.inforoute21.fr",  "Côte-d'Or",               NULL, "lastimage.mp4", NULL },
  { "www.inforoute11.fr",  "Aude",                    "last_image.jpeg", NULL, NULL },
  { "www.inforoute57.fr",  "Moselle",                 NULL, NULL, NULL },
  { "www.inforoute04.fr",  "Alpes-de-Haute-Provence", NULL, NULL, NULL },
  { "www.inforoute12.fr",  "Aveyron",                 NULL, NULL, NULL },
  { "www.inforoute15.fr",  "Cantal",                  NULL, NULL, NULL },
  { "www.inforoute25.fr",  "Doubs",                   NULL, NULL, NULL },
  { "www.inforoute30.fr",  "Gard",                    NULL, NULL, NULL },
  { "www.inforoute39.fr",  "Jura",                    NULL, NULL, NULL },
  { "www.inforoute43.fr",  "Haute-Loire",             NULL, NULL, NULL },
  { "www.inforoute48.fr",  "Lozère",                  NULL, NULL, NULL },
  { "www.inforoute74.fr",  "Haute-Savoie",            NULL, NULL, NULL },
  { "www.inforoute81.fr",  "Tarn",                    NULL, NULL, NULL },
};
#define IR_N ((int)(sizeof IR_TENANTS / sizeof *IR_TENANTS))

static int ends_with(const char *s, const char *suf) {
  size_t a = strlen(s), b = strlen(suf);
  return a >= b && strcmp(s + a - b, suf) == 0;
}

static int is_secret_key(const char *k) {
  return !strcmp(k, "host") || !strcmp(k, "username") ||
         !strcmp(k, "password") || !strcmp(k, "port");
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  static const char *const hdrs[] = {
    "Content-Type: application/x-www-form-urlencoded",
    "Accept: application/json", NULL };
  int n = 0, ok = 0; long nogeo = 0, noframe = 0, repeats = 0;
  char **seen = NULL; int nseen = 0, seencap = 0;
  for (int t = 0; t < IR_N; t++) {
    const ir_tenant *T = &IR_TENANTS[t];
    char url[160], site[96];
    snprintf(url, sizeof url, "https://%s%s", T->host, IR_PATH);
    snprintf(site, sizeof site, "https://%s/", T->host);
    cJSON *doc = feed_post_json(ctx->http, url, "action=383", hdrs, 30000);
    cJSON *feats = doc ? cJSON_GetObjectItem(doc, "features") : NULL;
    if (!cJSON_IsArray(feats)) {
      char st[96]; camw_last_status(st, sizeof st);
      camw_tenant_failed(sink, IR_ID, T->host, url, st);
      cJSON_Delete(doc);
      continue;
    }
    ok++;
    cJSON *f;
    cJSON_ArrayForEach(f, feats) {
      cJSON *pr = cJSON_GetObjectItem(f, "properties");
      cJSON *g = cJSON_GetObjectItem(f, "geometry");
      cJSON *co = g ? cJSON_GetObjectItem(g, "coordinates") : NULL;
      double lon = NAN, lat = NAN;
      if (cJSON_GetArraySize(co) >= 2) {
        jo_num_of(cJSON_GetArrayItem(co, 0), &lon);
        jo_num_of(cJSON_GetArrayItem(co, 1), &lat);
      }
      if (!camw_geo_ok(lat, lon)) { nogeo++; continue; }
      const char *idw = jo_sv(pr, "id_webcam"), *titre = jo_sv(pr, "titre");
      const char *cfg = jo_sv(pr, "config"), *tm = jo_sv(pr, "type_media");
      const char *dossier = jo_sv(pr, "url_dossier"), *distant = jo_sv(pr, "url_distant");

      char img[512] = "", strm[512] = "";
      if (distant && *distant && cfg &&
          (!strcmp(cfg, "animation") || !strcmp(cfg, "urlfixe"))) {
        if (ends_with(distant, ".cgi")) snprintf(strm, sizeof strm, "%s", distant);
        else snprintf(img, sizeof img, "%s", distant);
      } else if (cfg && !strcmp(cfg, "local") && dossier && tm) {
        const char *file = !strcmp(tm, "IMAGE") ? T->f_image
                         : !strcmp(tm, "VIDEO") ? T->f_video
                         : !strcmp(tm, "DEFILEMENT_IMAGE") ? T->f_defil : NULL;
        if (file) {
          const char *sep = ends_with(dossier, "/") ? "" : "/";
          if (!strcmp(tm, "VIDEO")) snprintf(strm, sizeof strm, "%s%s%s", dossier, sep, file);
          else snprintf(img, sizeof img, "%s%s%s", dossier, sep, file);
        }
      }
      if (!img[0] && !strm[0]) noframe++;

      char idb[96];
      snprintf(idb, sizeof idb, "%s:%s", T->host, idw ? idw : "?");
      char name[300];
      if (titre && *titre) snprintf(name, sizeof name, "%s", titre);
      else snprintf(name, sizeof name, "Inforoute %s camera %s", T->dept, idw ? idw : "");

      cam_kv more[32];
      int nm = 0;
      for (cJSON *m = pr ? pr->child : NULL; m && nm < 28; m = m->next) {
        if (!m->string || is_secret_key(m->string)) continue;
        memset(&more[nm], 0, sizeof more[nm]);
        more[nm].k = m->string;
        if (cJSON_IsString(m)) more[nm].sv = m->valuestring;
        else if (cJSON_IsNumber(m)) { more[nm].is_num = 1; more[nm].nv = m->valuedouble; }
        else more[nm].is_null = 1;
        nm++;
      }
      memset(&more[nm], 0, sizeof more[nm]);
      more[nm].k = "site"; more[nm].sv = site; nm++;
      memset(&more[nm], 0, sizeof more[nm]);
      more[nm].k = "departement"; more[nm].sv = T->dept; nm++;
      memset(&more[nm], 0, sizeof more[nm]);
      more[nm].k = "media_folder"; more[nm].sv = dossier; nm++;
      memset(&more[nm], 0, sizeof more[nm]);
      more[nm].k = "active"; more[nm].is_bool = 1;
      more[nm].bv = !(jo_sv(pr, "actif") && !strcmp(jo_sv(pr, "actif"), "0")); nm++;

      const char *src = jo_sv(pr, "source");
      char op[160];
      if (src && *src) snprintf(op, sizeof op, "%s", src);
      else snprintf(op, sizeof op, "Inforoute %s", T->dept);
      camw_cam c = {
        .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
        .country = "FR",
        .url = (!img[0] && !strm[0]) ? dossier : NULL,
        .image_url = img[0] ? img : NULL, .stream_url = strm[0] ? strm : NULL,
        .operator_ = op, .region = "france", .camera_id = idb,
        .geo_provenance = "operator-published", .geo_precision = "exact",
        .more = more, .nmore = nm,
      };
      /* The same camera listed by several tenants (the shared DIR Massif
       * Central set) has the same position and link, i.e. the same camera
       * uid: write it once per run (rule 4 identity), count the repeats. */
      const char *lk = c.url ? c.url : c.image_url ? c.image_url : c.stream_url;
      char key[700];
      snprintf(key, sizeof key, "%.4f:%.4f:%s", lat, lon, lk ? lk : name);
      int dup = 0;
      for (int s2 = 0; s2 < nseen; s2++)
        if (!strcmp(seen[s2], key)) { dup = 1; break; }
      if (dup) { repeats++; continue; }
      if (nseen == seencap) {
        seencap = seencap ? seencap * 2 : 256;
        char **ns = realloc(seen, (size_t)seencap * sizeof *seen);
        if (!ns) { repeats++; continue; }
        seen = ns;
      }
      seen[nseen++] = strdup(key);
      if (camw_upsert(ctx, sink, "inforoute_fr", &c) >= 0) n++;
    }
    cJSON_Delete(doc);
  }
  for (int s2 = 0; s2 < nseen; s2++) free(seen[s2]);
  free(seen);
  if (ok == 0) return -1;
  camw_skipped(sink, IR_ID, "inforoute tenants", n, nogeo,
               "webcams listed without a point geometry");
  fprintf(stderr, "[%s] upserted %d cameras from %d/%d tenants (%ld without "
                  "position, %ld without a resolvable frame, %ld listed again "
                  "by another tenant)\n",
          IR_ID, n, ok, IR_N, nogeo, noframe, repeats);
  return 0;
}

static const source_def cam_world_inforoute_fr_def = {
  .id = IR_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: Inforoute département road webcams (France)",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 1800, .run = run,
  .url = "https://www.inforoutes06.fr" IR_PATH,
  .description = "Road webcams of the French départements on the Inforoute "
                 "platform (15 tenants): per-camera position, title, media "
                 "type, operator, active flag and the still or stream URL "
                 "where the platform publishes it.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_inforoute_fr_def)
