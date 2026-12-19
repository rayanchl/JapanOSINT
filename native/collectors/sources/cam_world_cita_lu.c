/* cam_world_cita_lu.c — CITA motorway cameras (Luxembourg).
 *
 * OSIRIS region 'luxembourg' (src/app/api/cctv/luxembourg.ts, MIT): the KML
 * behind CITA's (Contrôle et Information du Trafic sur les Autoroutes) camera
 * map — <Placemark id="camera_<n>"> with a label ("A6 - Camera 3") and the
 * camera's own <coordinates>. The still for camera <n> is CITA's published
 * https://www.cita.lu/info_trafic/cameras/images/cccam_<n>.jpg and its map
 * frame https://www.cita.lu/webcam/map/<n> (the iframe in the placemark).
 *
 * The per-motorway pages (cita.lu/fr/webcam/<road>.html) carry each camera's
 * descriptive title (data-cam="cam-<n>" data-title="…"); they are read as
 * well, as OSIRIS did. A page that does not answer costs its cameras their
 * descriptive title, not their place: it is disclosed in-band per page.
 *
 * Differences from OSIRIS (rule 2): no Luxembourg bounding-box filter —
 * every placemark with a point is emitted.
 *
 * Each camera -> camera_upsert(..., "cita_lu"). */
#include "cam_world.inc"
#include "lib/htmlparse.h"

#define CITA_KML "https://www.cita.lu/kml/cameras.kml"
#define CITA_ID  "cam-cita-lu"

static const char *const NAME_PAGES[] = { "a1", "a3", "a4", "a6", "a7", "a13" };
#define N_PAGES (sizeof NAME_PAGES / sizeof *NAME_PAGES)

typedef struct { int n; char *title; } cita_name;

static void read_names(const char *html, cita_name **v, int *nv, int *cap) {
  const char *p = html;
  while ((p = strstr(p, "data-cam=\"cam-")) != NULL) {
    p += 14;
    int num = atoi(p);
    const char *t = strstr(p, "data-title=\"");
    const char *gt = strchr(p, '>');
    if (!t || (gt && t > gt)) continue;
    t += 12;
    const char *te = strchr(t, '"');
    if (!te) break;
    char *raw = strndup(t, (size_t)(te - t));
    char *title = html_strip(raw);
    free(raw);
    if (!title || !*title) { free(title); continue; }
    int dup = 0;
    for (int i = 0; i < *nv; i++) if ((*v)[i].n == num) { dup = 1; break; }
    if (dup) { free(title); continue; }
    if (*nv == *cap) {
      *cap = *cap ? *cap * 2 : 64;
      *v = realloc(*v, (size_t)*cap * sizeof **v);
    }
    (*v)[*nv].n = num; (*v)[*nv].title = title; (*nv)++;
  }
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  char *kml = feed_get_text(ctx->http, CITA_KML, 30000);
  if (!kml || !strstr(kml, "<Placemark")) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] fetch failed or not a KML: %s\n", CITA_ID, st);
    free(kml);
    return -1;
  }
  cita_name *names = NULL; int nn = 0, ncap = 0;
  for (size_t i = 0; i < N_PAGES; i++) {
    char url[96];
    snprintf(url, sizeof url, "https://www.cita.lu/fr/webcam/%s.html", NAME_PAGES[i]);
    char *html = feed_get_text(ctx->http, url, 20000);
    if (!html) {
      char st[96]; camw_last_status(st, sizeof st);
      camw_tenant_failed(sink, CITA_ID, NAME_PAGES[i], url, st);
      continue;
    }
    read_names(html, &names, &nn, &ncap);
    free(html);
  }

  int n = 0; long nogeo = 0;
  const char *cur = kml;
  while ((cur = strstr(cur, "<Placemark id=\"camera_")) != NULL) {
    const char *end = strstr(cur, "</Placemark>");
    if (!end) break;
    int num = atoi(cur + 22);
    char label[160]; label[0] = 0;
    const char *ln = strstr(cur, "<name>");
    if (ln && ln < end) {
      ln += 6;
      const char *le = strstr(ln, "</name>");
      if (le && le < end) snprintf(label, sizeof label, "%.*s", (int)(le - ln), ln);
    }
    double lon = NAN, lat = NAN;
    const char *co = strstr(cur, "<coordinates>");
    if (co && co < end) {
      char *ep; co += 13;
      lon = strtod(co, &ep);
      if (ep != co && *ep == ',') { const char *q = ep + 1; lat = strtod(q, &ep); if (ep == q) lat = NAN; }
      else lon = NAN;
    }
    if (!camw_geo_ok(lat, lon)) { nogeo++; cur = end + 12; continue; }
    const char *title = NULL;
    for (int i = 0; i < nn; i++) if (names[i].n == num) { title = names[i].title; break; }
    /* "A6 - Camera 3" -> road "A6" */
    char road[8]; road[0] = 0;
    if ((label[0] == 'A' || label[0] == 'B') && label[1] >= '0' && label[1] <= '9') {
      size_t i = 1;
      while (label[i] >= '0' && label[i] <= '9' && i < 6) i++;
      snprintf(road, sizeof road, "%.*s", (int)i, label);
    }
    char name[320];
    if (title && road[0]) snprintf(name, sizeof name, "%s · %s", road, title);
    else if (title) snprintf(name, sizeof name, "%s", title);
    else if (label[0]) snprintf(name, sizeof name, "%s", label);
    else snprintf(name, sizeof name, "CITA camera %d", num);
    char idb[16], img[128], frame[96];
    snprintf(idb, sizeof idb, "%d", num);
    snprintf(img, sizeof img,
             "https://www.cita.lu/info_trafic/cameras/images/cccam_%d.jpg", num);
    snprintf(frame, sizeof frame, "https://www.cita.lu/webcam/map/%d", num);
    cam_kv more[3] = {
      { .k = "label", .sv = label[0] ? label : NULL },
      { .k = "title", .sv = title },
      { .k = "road", .sv = road[0] ? road : NULL },
    };
    camw_cam c = {
      .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
      .country = "LU", .url = frame, .image_url = img,
      .operator_ = "CITA (Administration des ponts et chaussées)",
      .region = "luxembourg", .camera_id = idb,
      .geo_provenance = "operator-published", .geo_precision = "exact",
      .more = more, .nmore = 3,
    };
    if (camw_upsert(ctx, sink, "cita_lu", &c) >= 0) n++;
    cur = end + 12;
  }
  camw_skipped(sink, CITA_ID, CITA_KML, n, nogeo,
               "placemarks without a parseable point");
  for (int i = 0; i < nn; i++) free(names[i].title);
  free(names);
  free(kml);
  fprintf(stderr, "[%s] upserted %d cameras (%d titled, %ld without position)\n",
          CITA_ID, n, nn, nogeo);
  return 0;
}

static const source_def cam_world_cita_lu_def = {
  .id = CITA_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: CITA motorway cameras (LU)",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 3600, .run = run,
  .url = CITA_KML,
  .description = "Luxembourg's CITA motorway cameras from the camera-map KML, "
                 "with each camera's position, road, descriptive title and "
                 "still-image URL.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_cita_lu_def)
