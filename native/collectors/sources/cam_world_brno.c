/* cam_world_brno.c — DIC Brno (Brno traffic control centre) live cameras.
 *
 * OSIRIS region 'brno' (src/app/api/cctv/brno.ts, MIT). The operator's map
 * (doprava-brno.cz) reads its camera layers from a keyless feature service:
 *
 *   POST https://www.doprava-brno.cz/FeatureService/GetFeatures
 *        {"scale":…,"resolution":…,"extent":{xmin,ymin,xmax,ymax},
 *         "layerFilterList":[{"id":"Kamery point live"},{"id":"Kamery point"}]}
 *   -> {"layers":[{"id":…,"featureList":[{"id":<uuid>,"x":…,"y":…}]}]}
 *
 * x/y are S-JTSK / Krovak East-North (EPSG:5514); they are converted to WGS84
 * here with OSIRIS's own transform (Krovak inverse on Bessel 1841, then a
 * three-parameter Helmert shift 589/76/480 m — metre-level, not survey grade,
 * which is why geo_precision says "converted"). The extent is the whole of
 * Czechia in S-JTSK, wider than OSIRIS's Brno box, so a camera the centre
 * adds outside Brno is not cut off (measured 2026-12-09: the same 9 live
 * cameras either way; "Kamery point", the still-camera layer the map also
 * names, answered an empty list — it is still asked every run).
 *
 * Each camera's name and live stream come from the operator's own maptip,
 *   GET /Map/CameraLiveMaptip?context={"id":"<uuid>"}
 * whose header is the camera's name and whose iframe is the DIC's own
 * YouTube live embed. That embed is read live from the operator, so it is
 * emitted here as the camera's stream_url (it is not a curated list). A
 * camera whose maptip does not answer is still emitted, named by its id.
 *
 * Each camera -> camera_upsert(..., "dic_brno"). */
#include "cam_world.inc"
#include "lib/htmlparse.h"
#include <ctype.h>

#define BR_ID   "cam-dic-brno"
#define BR_SITE "https://www.doprava-brno.cz"
#define BR_FEAT BR_SITE "/FeatureService/GetFeatures"

/* ---- S-JTSK (Krovak) -> WGS84, OSIRIS brno.ts, EPSG:5514 constants ---- */
#define RAD (M_PI / 180.0)
static void sjtsk_to_wgs84(double x, double y, double *olat, double *olon) {
  const double A_B = 6377397.155, F_B = 1 / 299.1528128;
  const double E2 = 2 * F_B - F_B * F_B, E = sqrt(E2);
  const double PHI_C = 49.5 * RAD, LAMBDA_O = (24 + 50.0 / 60) * RAD;
  const double ALPHA_C = (30 + 17.0 / 60 + 17.30311 / 3600) * RAD;
  const double PHI_P = 78.5 * RAD, K_P = 0.9999;
  const double A = (A_B * sqrt(1 - E2)) / (1 - E2 * pow(sin(PHI_C), 2));
  const double B = sqrt(1 + (E2 * pow(cos(PHI_C), 4)) / (1 - E2));
  const double G0 = asin(sin(PHI_C) / B);
  const double T0 = (tan(M_PI / 4 + G0 / 2) *
                     pow((1 + E * sin(PHI_C)) / (1 - E * sin(PHI_C)), (E * B) / 2)) /
                    pow(tan(M_PI / 4 + PHI_C / 2), B);
  const double N = sin(PHI_P), R0 = (K_P * A) / tan(PHI_P);
  /* krovakToBessel(southing=-y, westing=-x) */
  double s = -y, w = -x;
  double r = hypot(s, w);
  double d = atan2(w, s) / sin(PHI_P);
  double t = 2 * (atan(pow(R0 / r, 1 / N) * tan(M_PI / 4 + PHI_P / 2)) - M_PI / 4);
  double u = asin(cos(ALPHA_C) * sin(t) - sin(ALPHA_C) * cos(t) * cos(d));
  double v = asin((cos(t) * sin(d)) / cos(u));
  double phi = u;
  for (int i = 0; i < 8; i++)
    phi = 2 * (atan(pow(T0, -1 / B) * pow(tan(u / 2 + M_PI / 4), 1 / B) *
                    pow((1 + E * sin(phi)) / (1 - E * sin(phi)), E / 2)) - M_PI / 4);
  double lat = phi, lng = LAMBDA_O - v / B;
  /* Bessel -> WGS84 (three-parameter shift) */
  double nb = A_B / sqrt(1 - E2 * pow(sin(lat), 2));
  double X = nb * cos(lat) * cos(lng) + 589;
  double Y = nb * cos(lat) * sin(lng) + 76;
  double Z = nb * (1 - E2) * sin(lat) + 480;
  const double aw = 6378137, fw = 1 / 298.257223563, e2w = 2 * fw - fw * fw;
  double p = hypot(X, Y);
  double ph = atan2(Z, p * (1 - e2w));
  for (int i = 0; i < 6; i++)
    ph = atan2(Z + (e2w * aw * sin(ph)) / sqrt(1 - e2w * pow(sin(ph), 2)), p);
  *olat = ph / RAD;
  *olon = atan2(Y, X) / RAD;
}

/* In place: &#NNN; &#xHH; (as UTF-8), &nbsp; (as a space), &amp; &quot;
 * &apos; &lt; &gt;. The maptip header writes "M&#218;K Hlinky". Decoding
 * never lengthens the string (an entity is at least as long as its UTF-8). */
static void entities_decode(char *s) {
  char *w = s;
  for (const char *r = s; *r; ) {
    if (*r == '&') {
      const char *semi = strchr(r, ';');
      if (semi && semi - r <= 10) {
        unsigned long cp = 0; int ok = 0;
        if (r[1] == '#') {
          char *end;
          cp = (r[2] == 'x' || r[2] == 'X') ? strtoul(r + 3, &end, 16)
                                            : strtoul(r + 2, &end, 10);
          ok = end == semi && cp > 0 && cp < 0x110000;
        } else {
          static const struct { const char *n; char c; } E[] = {
            {"nbsp", ' '}, {"amp", '&'}, {"quot", '"'}, {"apos", '\''},
            {"lt", '<'}, {"gt", '>'} };
          for (size_t i = 0; i < sizeof E / sizeof *E; i++)
            if ((size_t)(semi - r - 1) == strlen(E[i].n) &&
                !strncmp(r + 1, E[i].n, strlen(E[i].n))) { cp = (unsigned char)E[i].c; ok = 1; }
        }
        if (ok) {
          if (cp < 0x80) *w++ = (char)cp;
          else if (cp < 0x800) { *w++ = (char)(0xC0 | (cp >> 6)); *w++ = (char)(0x80 | (cp & 0x3F)); }
          else if (cp < 0x10000) { *w++ = (char)(0xE0 | (cp >> 12)); *w++ = (char)(0x80 | ((cp >> 6) & 0x3F)); *w++ = (char)(0x80 | (cp & 0x3F)); }
          else { *w++ = (char)(0xF0 | (cp >> 18)); *w++ = (char)(0x80 | ((cp >> 12) & 0x3F)); *w++ = (char)(0x80 | ((cp >> 6) & 0x3F)); *w++ = (char)(0x80 | (cp & 0x3F)); }
          r = semi + 1;
          continue;
        }
      }
    }
    *w++ = *r++;
  }
  *w = 0;
}

/* Maptip -> name (header div text) and the 11-char YouTube id. */
static void read_maptip(const char *html, char **name, char yt[12],
                        char *embed, size_t ecap) {
  *name = NULL; yt[0] = 0; embed[0] = 0;
  const char *h = strstr(html, "class=\"header\"");
  if (h) h = strchr(h, '>');
  if (h) {
    const char *e = strstr(h + 1, "</div>");
    if (e) {
      char *raw = strndup(h + 1, (size_t)(e - h - 1));
      char *txt = raw ? html_strip(raw) : NULL;
      free(raw);
      if (txt) {
        entities_decode(txt);
        char *a = txt;
        while (*a == ' ' || *a == '\t' || *a == '\n' || *a == '\r') a++;
        size_t L = strlen(a);
        while (L && (a[L - 1] == ' ' || a[L - 1] == '\n' || a[L - 1] == '\r' || a[L - 1] == '\t')) L--;
        a[L] = 0;
        if (*a) *name = strdup(a);
        free(txt);
      }
    }
  }
  const char *y = strstr(html, "youtube.com/embed/");
  if (y) {
    y += 18;
    size_t k = 0;
    while (k < 11 && y[k] && (isalnum((unsigned char)y[k]) || y[k] == '_' || y[k] == '-')) {
      yt[k] = y[k]; k++;
    }
    yt[k] = 0;
    if (k != 11) yt[0] = 0;
    /* The iframe's own src, as the operator wrote it, up to its query. */
    if (yt[0]) {
      const char *a = y - 18;
      while (a > html && a[-1] != '"' && a[-1] != '\'') a--;
      size_t m = 0;
      while (a[m] && a[m] != '?' && a[m] != '"' && a[m] != '&' && m + 1 < ecap) {
        embed[m] = a[m]; m++;
      }
      embed[m] = 0;
    }
  }
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  static const char *const hdrs[] = {
    "Content-Type: application/json; charset=utf-8",
    "Accept: application/json", NULL };
  /* Whole of Czechia in S-JTSK (EPSG:5514) — x -905k..-430k, y -1230k..-935k. */
  const char *body =
    "{\"scale\":100000,\"resolution\":30,"
    "\"extent\":{\"xmin\":-910000,\"ymin\":-1250000,\"xmax\":-420000,\"ymax\":-930000},"
    "\"layerFilterList\":[{\"id\":\"Kamery point live\"},{\"id\":\"Kamery point\"}]}";
  cJSON *doc = feed_post_json(ctx->http, BR_FEAT, body, hdrs, 30000);
  cJSON *layers = doc ? cJSON_GetObjectItem(doc, "layers") : NULL;
  if (!cJSON_IsArray(layers)) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] feature service failed: %s\n", BR_ID, st);
    cJSON_Delete(doc);
    return -1;
  }
  int n = 0; long nogeo = 0, notip = 0;
  cJSON *L;
  cJSON_ArrayForEach(L, layers) {
    const char *lid = jo_sv(L, "id");
    int live = lid && !strcmp(lid, "Kamery point live");
    cJSON *f;
    cJSON_ArrayForEach(f, cJSON_GetObjectItem(L, "featureList")) {
      const char *id = jo_sv(f, "id");
      double x = NAN, y = NAN;
      jo_num(f, "x", &x); jo_num(f, "y", &y);
      if (!id || !isfinite(x) || !isfinite(y)) { nogeo++; continue; }
      double lat, lon;
      sjtsk_to_wgs84(x, y, &lat, &lon);
      if (!camw_geo_ok(lat, lon)) { nogeo++; continue; }
      char *nm = NULL, yt[12] = "", strm[160] = "";
      if (live) {
        char turl[256];
        snprintf(turl, sizeof turl,
                 BR_SITE "/Map/CameraLiveMaptip?context=%%7B%%22id%%22%%3A%%22%s%%22%%7D", id);
        char *tip = feed_get_text(ctx->http, turl, 15000);
        if (tip) read_maptip(tip, &nm, yt, strm, sizeof strm);
        free(tip);
        if (!nm) notip++;
      }
      char name[300], ytid[12];
      snprintf(ytid, sizeof ytid, "%s", yt);
      if (nm) snprintf(name, sizeof name, "%s", nm);
      else snprintf(name, sizeof name, "DIC Brno camera %.8s", id);
      char sx[32], sy[32];
      snprintf(sx, sizeof sx, "%.0f", x); snprintf(sy, sizeof sy, "%.0f", y);
      cam_kv more[5] = {
        { .k = "layer", .sv = lid },
        { .k = "youtube_id", .sv = ytid[0] ? ytid : NULL },
        { .k = "sjtsk_x", .sv = sx },
        { .k = "sjtsk_y", .sv = sy },
        { .k = "icon", .sv = jo_sv(f, "img") },
      };
      camw_cam c = {
        .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
        .country = "CZ", .url = BR_SITE "/", .stream_url = strm[0] ? strm : NULL,
        .operator_ = "DIC Brno (Dopravní informační centrum Brno)",
        .region = "brno", .camera_id = id,
        .geo_provenance = "operator-published (S-JTSK, converted)",
        .geo_precision = "converted",
        .more = more, .nmore = 5,
      };
      /* All cameras share the site URL as their page, so the uid tail would
       * hang off it alone; the position keeps them apart, and so does the
       * stream when there is one. */
      if (strm[0]) c.url = strm;
      if (camw_upsert(ctx, sink, "dic_brno", &c) >= 0) n++;
      free(nm);
    }
  }
  cJSON_Delete(doc);
  camw_skipped(sink, BR_ID, BR_FEAT, n, nogeo, "cameras without an id or a usable position");
  if (notip > 0)
    jo_truncation_notice(sink, BR_ID, "CameraLiveMaptip", n, n,
                         "some live-camera maptips did not answer; those cameras "
                         "are emitted without name or stream",
                         "re-run; the maptip is read every run");
  fprintf(stderr, "[%s] upserted %d cameras (%ld without position, %ld "
                  "without maptip)\n", BR_ID, n, nogeo, notip);
  return 0;
}

static const source_def cam_world_brno_def = {
  .id = BR_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: DIC Brno live traffic cameras",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 3600, .run = run,
  .url = BR_FEAT,
  .description = "Brno traffic control centre (DIC Brno) live cameras from the "
                 "operator's map feature service: position (converted from "
                 "S-JTSK), name and the operator's own live stream.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_brno_def)
