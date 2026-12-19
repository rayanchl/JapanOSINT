/* cam_world_denmark_curated.c — Danish harbour, bridge and airfield webcams.
 *
 * OSIRIS region 'denmark' (src/app/api/cctv/denmark.ts, MIT), all rows except
 * the YouTube ones (those are the YouTube platform's, ported with the other
 * curated YouTube cameras). Denmark's road authority publishes no open camera
 * index, so OSIRIS catalogued cameras their operators publish themselves:
 * Øresundsbron, the Port of Hirtshals, Juelsminde Havn, Øst-Sjællands
 * Flyveklub (Kongsted airfield), Skagen Havn (Angelcam) and five harbours /
 * lighthouses on IPCamLive. Each row is the operator's own still or player
 * URL and the operator's page for it.
 *
 * Positions are the ones OSIRIS catalogued (site-level, not operator
 * coordinates): geo_provenance "osiris-curated", geo_uncertain.
 *
 * Ask before asserting: every run GETs each feed URL. One answering >= 400 (or
 * not at all) is not published as a camera and the count is stated in-band;
 * each published record carries the status it was checked with. Measured
 * 2026-12-09: every still 200 image/jpeg, every player page 200.
 *
 * Each camera -> camera_upsert(..., "denmark_curated"). */
#include "cam_world.inc"
#include "core/httpclient.h"

#define DK_ID "cam-denmark-curated"

typedef struct {
  const char *id; double lat, lon; const char *name, *city;
  const char *still;   /* image, or NULL */
  const char *stream;  /* embeddable player, or NULL */
  const char *page;    /* the operator's page for the camera */
  const char *op;
} dk_cam;

#define JM(n, la, lo, nm, file, slug) \
  {"juelsminde-" #n, la, lo, "Juelsminde, " nm, "Juelsminde", \
   "https://juelsmindehavn.dk/kamera/" file ".jpg", NULL, \
   "https://juelsmindehavn.dk/webcams/webcam-" #n "-" slug ".aspx", \
   "Juelsminde Havn & Marina"}
#define IPCL(a) "https://www.ipcamlive.com/player/player.php?alias=" a "&autoplay=1&mute=1"

static const dk_cam CAMS[] = {
  {"oresund-west", 55.5745, 12.8304, "Øresund Bridge, pylon camera looking west", "Øresund Bridge",
   "https://www.oresundsbron.com/cams/pylonwest", NULL,
   "https://www.oresundsbron.com/da/trafikinformation", "Øresundsbron"},
  {"hirtshals-north", 57.5943, 9.9628, "Port of Hirtshals, looking north", "Hirtshals",
   "https://data.portofhirtshals.dk/webcam/webcam.aspx?imgno=2", NULL,
   "https://portofhirtshals.dk/da/aktuelt/webcams/", "Port of Hirtshals"},
  {"hirtshals-east", 57.5941, 9.9632, "Port of Hirtshals, looking east", "Hirtshals",
   "https://data.portofhirtshals.dk/webcam/webcam.aspx?imgno=1", NULL,
   "https://portofhirtshals.dk/da/aktuelt/webcams/", "Port of Hirtshals"},
  JM(1, 55.7162, 10.0131, "Ny Marina", "Juelsmindemarina", "juelsminde-marine"),
  JM(2, 55.7149, 10.0168, "Gammel Havn entrance", "Juelsmindegammelhavnind", "gammel-havn-indsejlingen"),
  JM(3, 55.7161, 10.0182, "Østhavn 1", "Oesterhavnen1", "%C3%B8sthavn-1"),
  JM(4, 55.7164, 10.0186, "Østhavn 2", "Oesterhavnen2", "%C3%B8sthavn-2"),
  JM(5, 55.7146, 10.0163, "Gammel Havn", "Juelsmindegammelhavn2", "gammel-havn"),
  JM(6, 55.7159, 10.0138, "Ny Marina south-east", "Juelsmindemarinasydost", "juelsminde-marina-sydoest"),
  JM(7, 55.7166, 10.0134, "Ny Marina north", "Juelsmindemarinanord", "juelsminde-marina-nord"),
  JM(8, 55.7171, 10.0085, "Sandbjerg Marina", "sandbjergmarina", "sandbjerg-marina"),
  JM(9, 55.7156, 10.0157, "Pier 14", "Bro14", "bro14"),
  JM(10, 55.7144, 10.0151, "motorhome park", "autocamper", "autocamperpladsen"),
  {"kongsted-north", 55.2513, 12.0592, "Kongsted Airfield (EKKS), looking north", "Rønnede",
   "https://cam10.ekks.dk/snap.jpeg", NULL, "https://flyveklubben.dk/webcam/", "Øst-Sjællands Flyveklub"},
  {"kongsted-east", 55.2511, 12.0595, "Kongsted Airfield (EKKS), looking east", "Rønnede",
   "https://cam11.ekks.dk/snap.jpeg", NULL, "https://flyveklubben.dk/webcam/", "Øst-Sjællands Flyveklub"},
  {"skagen-havn", 57.7169, 10.5947, "Port of Skagen", "Skagen", NULL,
   "https://v.angelcam.com/iframe?v=ger2kj6brm&autoplay=1",
   "https://www.skagenhavn.dk/dk/havneudvidelsen/webcam", "Skagen Havn"},
  {"lynetteholm", 55.7048, 12.6316, "Lynetteholm construction site", "Copenhagen", NULL,
   IPCL("637257d5ebbe7"), "https://byoghavn.dk/lynetteholm/anlaegsarbejdet/", "By & Havn"},
  {"koge-marina", 55.4694, 12.1978, "Køge Marina", "Køge", NULL, IPCL("5ad4c210f1dee"),
   "https://www.koegemarina.dk/cms/?cmsid=589&pageid=19447", "Køge Marina"},
  {"hundested", 55.965, 11.8448, "Hundested Harbour", "Hundested", NULL, IPCL("5eabcbad22d0a"),
   "https://hundestedhavn.dk/webcamdk/", "Hundested Havn"},
  {"gyldendal", 56.5799, 8.7098, "Gyldendal Harbour", "Spøttrup", NULL, IPCL("gyldendalhavn"),
   "https://gyldendalhavn.dk/webcam/", "Gyldendal Havn"},
  {"sletterhage", 56.0951, 10.5129, "Sletterhage Lighthouse", "Helgenæs", NULL, IPCL("sletterhagefyr"),
   "https://www.sletterhagefyr.dk/", "Sletterhage Fyrs Venner"},
};
#define N_CAMS (sizeof CAMS / sizeof *CAMS)

static long url_alive(http_client *http, const char *url) {
  http_response r = {0};
  int rc = http_request(http, "GET", url, NULL, NULL, 0, 8000, 0, &r);
  long st = (rc == 0) ? r.status : 0;
  http_response_free(&r);
  return st;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int n = 0, answered = 0; long dead = 0;
  for (size_t i = 0; i < N_CAMS; i++) {
    const dk_cam *d = &CAMS[i];
    const char *feed = d->still ? d->still : d->stream;
    long st = url_alive(ctx->http, feed);
    if (st > 0) answered++;
    if (st == 0 || st >= 400) { dead++; continue; }
    char stb[24]; snprintf(stb, sizeof stb, "%ld", st);
    cam_kv more[2] = {
      { .k = "city", .sv = d->city },
      { .k = "url_http_status", .sv = stb },
    };
    camw_cam c = {
      .lat = d->lat, .lon = d->lon, .name = d->name, .camera_type = "webcam",
      .country = "DK", .url = d->page, .image_url = d->still,
      .stream_url = d->stream, .operator_ = d->op, .region = "denmark",
      .camera_id = d->id,
      .geo_provenance = "osiris-curated", .geo_precision = "site",
      .geo_uncertain = 1, .more = more, .nmore = 2,
    };
    if (camw_upsert(ctx, sink, "denmark_curated", &c) >= 0) n++;
  }
  if (answered == 0) {
    fprintf(stderr, "[%s] no feed answered\n", DK_ID);
    return -1;
  }
  if (dead > 0)
    jo_truncation_notice(sink, DK_ID, "internal://denmark-curated", n, (long)N_CAMS,
                         "catalogued cameras whose feed did not answer 2xx/3xx this run",
                         "none if transient; a feed that stays dead has been retired by its operator");
  fprintf(stderr, "[%s] upserted %d of %d cameras (%ld feeds not answering)\n",
          DK_ID, n, (int)N_CAMS, dead);
  return 0;
}

static const source_def cam_world_denmark_curated_def = {
  .id = DK_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: Danish harbour, bridge and airfield webcams (DK)",
  .layer = "cameras", .category = "infrastructure", .type = "dataset",
  .update_interval_sec = 3600, .run = run,
  .url = "internal://denmark-curated-webcams",
  .description = "Webcams Danish operators publish themselves (Øresundsbron, "
                 "Port of Hirtshals, Juelsminde Havn, Kongsted airfield, "
                 "harbours and lighthouses): still or player URL and operator "
                 "page, each checked live every run; positions are curated.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_denmark_curated_def)
