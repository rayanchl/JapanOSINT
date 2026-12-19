/* cam_world_curated_streams.c — the OSIRIS curated non-YouTube camera rows.
 *
 * The OSIRIS 'dataset' regions that are a hand-kept list of operator streams
 * rather than an index an operator publishes (src/app/api/cctv/<region>.ts,
 * MIT): bulgaria (bulgaria-fwcbg.generated.ts is EMPTY in OSIRIS, so only
 * its three manual rows exist), greece (Attiki Odos on IPCamLive), serbia,
 * macedonia, romania, poland (the Słupsk city-hall MJPEG; the 70 nadmorski24
 * HLS cameras are read live from their operator by cam_world_nadmorski24.c),
 * switzerland (the CHUV heliport Axis still; the Skyline rows are the Skyline
 * channel's), and the non-YouTube rows of public-webcams.generated.ts for the
 * regions public-webcams-nl, public-webcams-europe and public-webcams-rest
 * (the Americas list belongs to the Americas port). The YouTube rows of all
 * these lists are cam_world_youtube_curated.c's; Denmark's harbour list is
 * not here (it belongs to the Denmark port).
 *
 * Model: cam_curated_jp.c — every row is a real camera with its real URL, and
 * every row is ASKED on every run before it is published:
 *   - an IPCamLive alias -> https://ipcamlive.com/player/getcamerastreamstate
 *     .php?alias=<a> (the platform's own per-camera state, keyless; measured
 *     2026-12-09: a known alias answers {"details":{enabled,streamavailable,
 *     …}}, an unknown one an empty 200). enabled / streamavailable are stored.
 *   - anything else -> a GET of the still, else the stream, else the page.
 * 404/410 (or an unknown IPCamLive alias) = the camera is gone: not emitted,
 * counted in-band. No answer / 5xx = kept, `url_http_status:"unchecked"`. If
 * nothing could be checked at all the run returns -1 (rule 1).
 *
 * POSITIONS ARE NOT THE OPERATORS'. The curated regions were pinned by hand
 * in OSIRIS; public-webcams rows were geocoded by OSIRIS with OpenStreetMap
 * Nominatim from the caption or village name. Every row is geo_uncertain and
 * says which.
 *
 * PLATFORM NOTE (rule 5). About 85 of the public-webcams-nl rows are pages of
 * ONE family of Dutch webcam sites (webcam-<town>.nl/pages/cameras/<x>.php,
 * Wowza *.streamlock.net streams); bouw.live and live.netcamviewer.nl are two
 * more multi-camera hosts. None publishes a machine-readable index with
 * positions (checked 2026-12-09), so they stay rows here rather than being
 * claimed as a platform source.
 *
 * Rows generated from the stale clone's port of the OSIRIS lists on
 * 2026-12-09. Each camera -> camera_upsert(..., "osiris_curated"). */
#include "cam_world.inc"
#include "core/httpclient.h"

#define CST_ID "cam-curated-streams-world"

typedef struct {
  const char *region, *cc;
  double lat, lon;
  const char *name, *city, *source;
  const char *page, *image, *stream, *stream_type, *ipcam_alias;
  const char *geo_provenance, *geo_precision;
} st_row;

static const st_row ROWS[] = {
  {"poland", "PL", 54.4647454, 17.0268748, "Słupsk - Centrum (Ratusz)", "Słupsk", "Urząd Miasta Słupsk", NULL, NULL, "https://www.slupsk.pl/kamera2", "mjpeg", NULL, "osiris-curated", "unverified"},
  {"bulgaria", "BG", 42.662, 23.376, "Tsarigradsko Shose (UAB)", "Sofia", "UAB / KAMEPA", NULL, "https://cdn.uab.org/images/cctv/images/cctv/cctv_103/cctv.jpg", NULL, NULL, NULL, "osiris-curated", "unverified"},
  {"bulgaria", "BG", 42.704, 23.327, "Banishora / Opalchenska", "Sofia", "meteo.chavo.biz", NULL, "https://meteo.chavo.biz/Camera_streem/live_snap.jpg", NULL, NULL, NULL, "osiris-curated", "unverified"},
  {"bulgaria", "BG", 42.497, 27.47, "Burgas Center (Smart Burgas HLS)", "Burgas", "Smart Burgas", "https://www.weather-webcam.eu/cams/burgas-centar.html", NULL, "https://pics.smartburgas.eu/m3u8/burgas_town_Center.m3u8", "hls", NULL, "osiris-curated", "unverified"},
  {"greece", "GR", 38.0208, 23.8578, "I/C D. Plakentias", "Athens", "Attiki Odos", NULL, "https://ipcamlive.com/player/player.php?alias=cam128&autoplay=1", "https://ipcamlive.com/player/player.php?alias=cam128&autoplay=1", "iframe", "cam128", "osiris-curated", "unverified"},
  {"greece", "GR", 37.9906, 23.7947, "I/C Papagou", "Athens", "Attiki Odos", NULL, "https://ipcamlive.com/player/player.php?alias=cam231&autoplay=1", "https://ipcamlive.com/player/player.php?alias=cam231&autoplay=1", "iframe", "cam231", "osiris-curated", "unverified"},
  {"serbia", "RS", 44.817, 20.456, "Belgrade Live Cam", "Belgrade", "Uzivo Beograd", NULL, "https://stream.uzivobeograd.rs/live/cam_7.jpg", NULL, NULL, NULL, "osiris-curated", "unverified"},
  {"serbia", "RS", 42.997, 22.882, "Kalotina – Gradina Border (lane 1)", "Gradina", "AMSS / GKPP", NULL, NULL, "https://kamere.amss.org.rs/gradina1/gradina1.m3u8", "hls", NULL, "osiris-curated", "unverified"},
  {"macedonia", "MK", 42.149, 22.537, "Deve Bair – Gyueshevo Border", "Deve Bair", "Neotel / GKPP", NULL, NULL, "https://streaming1.neotel.net.mk/stream/deve_bair.m3u8", "hls", NULL, "osiris-curated", "unverified"},
  {"macedonia", "MK", 42.232, 21.718, "Tabanovce – Preševo Border", "Tabanovce", "Neotel / GKPP", NULL, NULL, "https://streaming1.neotel.net.mk/stream/tabanovce.m3u8", "hls", NULL, "osiris-curated", "unverified"},
  {"romania", "RO", 44.426, 26.102, "Bucharest Panorama", "Bucharest", "home-solutions.bg", NULL, "https://home-solutions.bg/cams/bukor.jpg", NULL, NULL, NULL, "osiris-curated", "unverified"},
  {"switzerland", "CH", 46.525, 6.642, "CHUV Heliport Webcam", "Lausanne", "chuv.ch", "https://wc-heli.chuv.ch/view/view.shtml", NULL, "https://wc-heli.chuv.ch/axis-cgi/jpg/image.cgi?resolution=640x480", "jpg", NULL, "osiris-curated", "unverified"},
  {"public-webcams-nl", "NL", 52.247777, 4.730493, "Westeinderplassen", "Aalsmeer", "Public Webcam", "https://webcam-aalsmeer.nl/pages/cameras/westeinderplassen.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.266944, 4.749338, "Windsurfclub Aalsmeer", "Aalsmeer", "Public Webcam", "https://webcam-aalsmeer.nl/pages/cameras/surfeiland.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.600854, 4.817099, "Highlands Bouwcam", "Alkmaar", "Public Webcam", "https://bouw.live/highlands-alkmaar/", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.449791, 5.651894, "Golfbaan Ameland", "Ameland", "Public Webcam", "https://webcams-ameland.nl/pages/cameras/golfbaan.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.459857, 5.807075, "Strandhotel Buren aan Zee", "Ameland", "Public Webcam", "https://www.ipcamlive.com/strandhotelburen", NULL, "https://www.ipcamlive.com/player/player.php?alias=strandhotelburen&autoplay=1", "iframe", "strandhotelburen", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.434384, 5.77464, "Veerhaven Nes", "Ameland", "Public Webcam", "https://webcams-ameland.nl/pages/cameras/nes-haven.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.406347, 5.74825, "Vliegveld (helispot)", "Ameland", "Public Webcam", "https://webcams-ameland.nl/pages/cameras/vliegveld-helispot.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.406347, 5.74825, "Vliegveld (overzicht)", "Ameland", "Public Webcam", "https://webcams-ameland.nl/pages/cameras/vliegveld-overzicht.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.437492, 5.775524, "Waddenhaven Nes", "Ameland", "Public Webcam", "https://webcams-ameland.nl/pages/cameras/waddenhaven-nes.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.37308, 4.892453, "Bouwcam Zuidasdok", "Amsterdam", "Public Webcam", "https://bouw.live/zuidasdok-amsterdam/", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.746734, 5.221793, "Webcam PWN", "Andijk", "Public Webcam", "https://bouw.live/pwn-andijk/", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.726149, 5.961419, "Zicht op de sluis", "Blokzijl", "Public Webcam", "https://webcam-blokzijl.nl/pages/cameras/sluis.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.675121, 4.803109, "Oosterdelgebied (Veldzorg)", "Broek op Langedijk", "Public Webcam", "https://www.ipcamlive.com/veldzorg", NULL, "https://www.ipcamlive.com/player/player.php?alias=veldzorg&autoplay=1", "iframe", "veldzorg", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.377181, 3.388391, "Beachcam en Surfspots", "Cadzand-Bad", "Public Webcam", "https://live.netcamviewer.nl/beachcam-cadzand/1069", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.332564, 6.913514, "Eems (Noord)", "Delfzijl", "Public Webcam", "https://webcam-delfzijl.nl/pages/cameras/eems-noord.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.332564, 6.913514, "Eems (Zuid)", "Delfzijl", "Public Webcam", "https://webcam-delfzijl.nl/pages/cameras/eems-zuid.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.331908, 6.92943, "Haven", "Delfzijl", "Public Webcam", "https://webcam-delfzijl.nl/pages/cameras/haven.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.332564, 6.913514, "Vanaf Flat Hoogwatum", "Delfzijl", "Public Webcam", "https://webcam-delfzijl.nl/pages/cameras/hoogwatum.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.132235, 5.940653, "Bij Hotel Princenhof", "Eernewoude", "Public Webcam", "https://webcam-friesemeren.nl/pages/cameras/eernewoude.php", NULL, "https://5b8d2cbe62ad6.streamlock.net/live/eernewoude.stream/playlist.m3u8", "hls", NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.701811, 5.290932, "Oude Haven", "Enkhuizen", "Public Webcam", "https://webcam-enkhuizen.nl/pages/cameras/oude-haven.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.75772, 5.320694, "Zuiderzee Museum", "Enkhuizen", "Public Webcam", "https://webcam-enkhuizen.nl/pages/cameras/zuiderzee.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.17521, 5.4142, "Afvaloven", "Harlingen", "Public Webcam", "https://webcam-harlingen.nl/pages/cameras/afvaloven.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.17521, 5.4142, "Binnenhaven", "Harlingen", "Public Webcam", "https://webcam-harlingen.nl/pages/cameras/binnenhaven.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.176554, 5.403349, "Havenmond", "Harlingen", "Public Webcam", "https://webcam-harlingen.nl/pages/cameras/havenmond2.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.17521, 5.4142, "Havenmond (draaibare camera)", "Harlingen", "Public Webcam", "https://webcam-harlingen.nl/pages/cameras/havenmond.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.021793, 5.204951, "Noorderhaven", "Harlingen", "Public Webcam", "https://webcam-harlingen.nl/pages/cameras/noorderhaven.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.182719, 5.414051, "Noorderpier", "Harlingen", "Public Webcam", "https://webcam-harlingen.nl/pages/cameras/noorderpier.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.17521, 5.4142, "Vanaf de Kerktoren", "Harlingen", "Public Webcam", "https://webcam-harlingen.nl/pages/cameras/kerktoren.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.181374, 5.416621, "Vissershaven", "Harlingen", "Public Webcam", "https://webcam-harlingen.nl/pages/cameras/vissershaven.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.171564, 5.41068, "Willemshaven", "Harlingen", "Public Webcam", "https://webcam-harlingen.nl/pages/cameras/willemshaven.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.17521, 5.4142, "Willemshaven (Cam 2)", "Harlingen", "Public Webcam", "https://webcam-harlingen.nl/pages/cameras/willemshaven2.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.17521, 5.4142, "Windmolen webcam", "Harlingen", "Public Webcam", "https://webcam-harlingen.nl/pages/cameras/windmolen.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.17521, 5.4142, "Z.O. Singel", "Harlingen", "Public Webcam", "https://webcam-harlingen.nl/pages/cameras/zo-singel.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.171844, 5.408823, "Zuiderpier", "Harlingen", "Public Webcam", "https://webcam-harlingen.nl/pages/cameras/zuiderpier.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.252319, 6.795526, "Natuurgebied Kristalbad", "Hengelo", "Public Webcam", "https://live.netcamviewer.nl/Webcam-Waterschap-Vechtstromen/854", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.224137, 5.17194, "Bouwcam bij Station NS", "Hilversum", "Public Webcam", "https://bouw.live/stationshart-hilversum/", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.191154, 5.145925, "Vliegveld", "Hilversum", "Public Webcam", "https://webcam-airport.nl/pages/cameras/hilversum.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.976359, 4.124379, "Berghaven", "Hoek van Holland", "Public Webcam", "https://webcam-hoekvanholland.nl/pages/cameras/berghaven.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.977162, 4.131453, "Hoekse Watersportvereniging", "Hoek van Holland", "Public Webcam", "https://webcam-hoekvanholland.nl/pages/cameras/strand.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.977162, 4.131453, "Monding Nieuwe Waterweg", "Hoek van Holland", "Public Webcam", "https://webcam-hoekvanholland.nl/pages/cameras/waterweg-ingang.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.977162, 4.131453, "Nieuwe Waterweg (draaibaar)", "Hoek van Holland", "Public Webcam", "https://webcam-hoekvanholland.nl/pages/cameras/waterweg-hvh.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.726426, 6.493081, "Vliegveld (Oost)", "Hoogeveen", "Public Webcam", "https://webcam-airport.nl/pages/cameras/hoogeveen-oost.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.726426, 6.493081, "Vliegveld (West)", "Hoogeveen", "Public Webcam", "https://webcam-airport.nl/pages/cameras/hoogeveen-west.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.555948, 5.90333, "Skyline", "Kampen", "Public Webcam", "https://webcam-kampen.nl/pages/cameras/skyline.php", NULL, "https://584b389d712f9.streamlock.net/live/kampen.stream/playlist.m3u8", "hls", NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.559566, 5.918869, "Stadsbrug", "Kampen", "Public Webcam", "https://webcam-kampen.nl/pages/cameras/stadsbrug.php", NULL, "https://584b389d712f9.streamlock.net/live/kampen2.stream/playlist.m3u8", "hls", NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.502566, 5.41283, "Marina Lelystad Haven", "Lelystad", "Public Webcam", "https://webcam-lelystad.nl/pages/cameras/haven.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.515095, 5.476891, "Marina Lelystad Havenmond", "Lelystad", "Public Webcam", "https://webcam-lelystad.nl/pages/cameras/havenmond.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 50.849411, 5.69572, "Sint Servaasbrug", "Maastricht", "Public Webcam", "https://webcam-maastricht.nl/pages/cameras/servaasbrug.php", NULL, "https://565c3c746b763.streamlock.net/live/maastricht.stream/playlist.m3u8", "hls", NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 50.849073, 5.68863, "Vrijthof", "Maastricht", "Public Webcam", "https://webcam-maastricht.nl/pages/cameras/vrijthof.php", NULL, "https://565c3c746b763.streamlock.net/live/maastricht2.stream/playlist.m3u8", "hls", NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.811147, 4.994846, "Vliegveld (Cam 1)", "Middenmeer", "Public Webcam", "https://webcam-airport.nl/pages/cameras/middenmeer.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.811147, 4.994846, "Vliegveld (Cam 2)", "Middenmeer", "Public Webcam", "https://webcam-airport.nl/pages/cameras/middenmeer-draaibaar.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.469147, 5.085135, "Gouwzee", "Monnickendam", "Public Webcam", "https://webcam-monnickendam.nl/pages/cameras/gouwzee.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.463562, 5.035737, "Jachthaven", "Monnickendam", "Public Webcam", "https://webcam-monnickendam.nl/pages/cameras/jachthaven.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.036715, 5.083612, "Down Under Recreatie", "Nieuwegein", "Public Webcam", "https://rtsp.me/embed/eY9ftGB2", NULL, "https://rtsp.me/embed/eY9ftGB2", "iframe", NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.065016, 5.809825, "Vanaf Restaurant De Oude Schouw", "Oude Schouw", "Public Webcam", "https://webcam-friesemeren.nl/pages/cameras/oude-schouw.php", NULL, "https://6162417352ffd.streamlock.net/live/oudeschouw.stream/playlist.m3u8", "hls", NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.992127, 5.552868, "De Wijde EE", "Oudega", "Public Webcam", "https://webcam-friesemeren.nl/pages/cameras/wijde-ee.php", NULL, "https://6162417352ffd.streamlock.net/live/iesicht.stream/playlist.m3u8", "hls", NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.870991, 4.592648, "Scheepvaart op de Nieuwe Maas", "Ridderkerk", "Public Webcam", "https://webcam-rotterdam.nl/pages/cameras/ridderkerk.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.924442, 4.47775, "Bij HAL 4", "Rotterdam", "Public Webcam", "https://webcam-rotterdam.nl/pages/cameras/hal4.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.924442, 4.47775, "Terras Hotel New York", "Rotterdam", "Public Webcam", "https://webcam-rotterdam.nl/pages/cameras/hotel-new-york.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.924442, 4.47775, "Van Brienenoordbrug / De Kuip", "Rotterdam", "Public Webcam", "https://webcam-rotterdam.nl/pages/cameras/de-esch.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.996705, 7.022665, "Vliegveld", "Stadskanaal", "Public Webcam", "https://webcam-airport.nl/pages/cameras/stadskanaal.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.045489, 5.783684, "Jachthaven", "Terherne", "Public Webcam", "https://webcam-friesemeren.nl/pages/cameras/terherne.php", NULL, "https://6162417352ffd.streamlock.net/live/terherne.stream/playlist.m3u8", "hls", NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.298843, 3.842204, "Vanaf Brasserie Westbeer (Oost)", "Terneuzen", "Public Webcam", "https://webcam-terneuzen.nl/pages/cameras/oost.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.298843, 3.842204, "Vanaf Brasserie Westbeer (West)", "Terneuzen", "Public Webcam", "https://webcam-terneuzen.nl/pages/cameras/west.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.333906, 5.351491, "Brandarisplein Hotel NAP", "Terschelling", "Public Webcam", "https://webcam-brandaris.nl/pages/cameras/hotel-nap.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.357741, 5.216581, "Haven", "Terschelling", "Public Webcam", "https://webcam-brandaris.nl/pages/cameras/jachthaven.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.333906, 5.351491, "Haven bij VVV kantoor", "Terschelling", "Public Webcam", "https://webcam-brandaris.nl/pages/cameras/vvv-terschelling.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.333906, 5.351491, "Havenkom", "Terschelling", "Public Webcam", "https://webcam-brandaris.nl/pages/cameras/havenkom.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.333906, 5.351491, "Havenplein en Veerkade", "Terschelling", "Public Webcam", "https://webcam-brandaris.nl/pages/cameras/veerkade.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.333906, 5.351491, "Vanaf Hotel Schylge (Oost)", "Terschelling", "Public Webcam", "https://webcam-brandaris.nl/pages/cameras/hotel-schylge-oost.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.333906, 5.351491, "Vanaf Hotel Schylge (West)", "Terschelling", "Public Webcam", "https://webcam-brandaris.nl/pages/cameras/hotel-schylge-west.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.242407, 6.050696, "Vliegveld", "Teuge", "Public Webcam", "https://webcam-airport.nl/pages/cameras/teuge.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Bij Surfschool Foamball", "Texel", "Public Webcam", "https://webcams-texel.nl/pages/cameras/surfschool-foamball.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Havenmond Oudeschild", "Texel", "Public Webcam", "https://webcams-texel.nl/pages/cameras/havenmond-oudeschild.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Lammetjes cam", "Texel", "Public Webcam", "https://webcams-texel.nl/pages/cameras/lammetjes-cam.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Veerbootkade", "Texel", "Public Webcam", "https://webcams-texel.nl/pages/cameras/veerboot.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Vuurtoren bij De Cocksdorp", "Texel", "Public Webcam", "https://webcams-texel.nl/pages/cameras/vuurtoren.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.044391, 4.858037, "Waddenhaven", "Texel", "Public Webcam", "https://webcams-texel.nl/pages/cameras/jachthaven.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.041357, 4.853246, "Werkhaven Oudeschild", "Texel", "Public Webcam", "https://webcams-texel.nl/pages/cameras/werkhaven-oudeschild.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Zeehondenbassin Ecomare", "Texel", "Public Webcam", "https://webcams-texel.nl/pages/cameras/zeehondjes-cam.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Zicht op De Koog", "Texel", "Public Webcam", "https://webcams-texel.nl/pages/cameras/de-koog.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.090701, 5.121563, "Bouw High Five", "Utrecht", "Public Webcam", "https://bouw.live/high-five-utrecht/", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.090701, 5.121563, "Bouwcam Beurskwartier", "Utrecht", "Public Webcam", "https://bouw.live/beurskwartier-utrecht/", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.922786, 4.329563, "Vanaf Restaurant 't Platje (Oost)", "Vlaardingen", "Public Webcam", "https://webcam-vlaardingen.nl/pages/cameras/oost.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.922786, 4.329563, "Vanaf Restaurant 't Platje (West)", "Vlaardingen", "Public Webcam", "https://webcam-vlaardingen.nl/pages/cameras/west.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.202995, 4.994913, "Havenmond", "Vlieland", "Public Webcam", "https://webcamvlieland.nl/pages/cameras/havenmond.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.296537, 5.090079, "Jachthaven Vlieland", "Vlieland", "Public Webcam", "https://webcamvlieland.nl/pages/cameras/haven.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.202995, 4.994913, "Veerkade", "Vlieland", "Public Webcam", "https://webcamvlieland.nl/pages/cameras/vvv_vlieland.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.448093, 3.569799, "Jachthaven en Het Arsenaal", "Vlissingen", "Public Webcam", "https://webcams-vlissingen.nl/pages/cameras/jachthaven.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.448093, 3.569799, "Rede en ingang Kazematten", "Vlissingen", "Public Webcam", "https://webcams-vlissingen.nl/pages/cameras/rede.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.448093, 3.569799, "Scheldemonding vanaf de Boulevard", "Vlissingen", "Public Webcam", "https://webcams-vlissingen.nl/pages/cameras/scheldemonding.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.448093, 3.569799, "Strand en boulevard", "Vlissingen", "Public Webcam", "https://webcams-vlissingen.nl/pages/cameras/strand.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.444083, 3.596537, "Westerschelde Ferry", "Vlissingen", "Public Webcam", "https://webcams-vlissingen.nl/pages/cameras/westerschelde-ferry.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.235583, 5.70508, "Slechtvalken St. Martinuskerk", "Weert", "Public Webcam", "https://live.netcamviewer.nl/Valkennest-Weert/1052", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.442493, 4.829861, "Nabij de Wilhelminasluis", "Zaandam", "Public Webcam", "https://webcam-zaanzicht.nl/pages/cameras/zaandam.php", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.514565, 6.09772, "Nieuwe Veemarkt (Bouw)", "Zwolle", "Public Webcam", "https://bouw.live/nieuwe-veemarkt-zwolle/", NULL, NULL, NULL, NULL, "osiris-nominatim", "place-name geocode"},
};
#define N_ROWS ((int)(sizeof ROWS / sizeof *ROWS))

static long cst_get(http_client *http, const char *url, char **body) {
  http_response r = {0};
  if (body) *body = NULL;
  /* GET, not HEAD (several operators answer 405 to HEAD); short timeout and
   * no retries: a live MJPEG never ends and is reported as unchecked. */
  int rc = http_request(http, "GET", url, NULL, NULL, 0, 8000, 0, &r);
  long st = (rc == 0) ? r.status : 0;
  if (body && st >= 200 && st < 300) { *body = r.body; r.body = NULL; }
  http_response_free(&r);
  return st;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int n = 0, checked = 0, gone = 0, unchecked = 0;
  for (int i = 0; i < N_ROWS; i++) {
    const st_row *r = &ROWS[i];
    /* An Axis "jpg" stream is a still. */
    int still_stream = r->stream_type && !strcmp(r->stream_type, "jpg");
    const char *image  = r->image ? r->image : (still_stream ? r->stream : NULL);
    const char *stream = still_stream ? NULL : r->stream;
    char statbuf[24], enabled[8], avail[8];
    enabled[0] = avail[0] = 0;
    long st;
    if (r->ipcam_alias) {
      char q[256], *body = NULL;
      snprintf(q, sizeof q,
               "https://ipcamlive.com/player/getcamerastreamstate.php?alias=%s",
               r->ipcam_alias);
      st = cst_get(ctx->http, q, &body);
      if (st >= 200 && st < 300) {
        cJSON *j = body ? cJSON_Parse(body) : NULL;
        cJSON *d = j ? cJSON_GetObjectItem(j, "details") : NULL;
        if (!cJSON_IsObject(d)) st = 404;        /* unknown alias: gone */
        else {
          const char *v;
          if ((v = jo_sv(d, "enabled")))         snprintf(enabled, sizeof enabled, "%s", v);
          if ((v = jo_sv(d, "streamavailable"))) snprintf(avail, sizeof avail, "%s", v);
        }
        cJSON_Delete(j);
      }
      free(body);
    } else {
      const char *target = image ? image : stream ? stream : r->page;
      st = cst_get(ctx->http, target, NULL);
    }
    if (st == 404 || st == 410) { checked++; gone++; continue; }
    if (st == 0 || st >= 500) unchecked++;
    else checked++;
    snprintf(statbuf, sizeof statbuf, "%ld", st);

    cam_kv more[8];
    int m = 0;
    memset(more, 0, sizeof more);
    more[m].k = "url_http_status";
    more[m].sv = (st == 0 || st >= 500) ? "unchecked" : statbuf; m++;
    if (r->city)        { more[m].k = "city";        more[m].sv = r->city;        m++; }
    if (r->stream_type) { more[m].k = "stream_type"; more[m].sv = r->stream_type; m++; }
    if (r->ipcam_alias) {
      more[m].k = "ipcamlive_alias"; more[m].sv = r->ipcam_alias; m++;
      if (enabled[0]) { more[m].k = "ipcamlive_enabled";          more[m].sv = enabled; m++; }
      if (avail[0])   { more[m].k = "ipcamlive_stream_available"; more[m].sv = avail;   m++; }
    }
    camw_cam c = {
      .lat = r->lat, .lon = r->lon, .name = r->name, .camera_type = "webcam",
      .country = r->cc, .url = r->page, .image_url = image, .stream_url = stream,
      .operator_ = r->source, .region = r->region,
      .geo_provenance = r->geo_provenance, .geo_precision = r->geo_precision,
      .geo_uncertain = 1, .more = more, .nmore = m,
    };
    if (camw_upsert(ctx, sink, "osiris_curated", &c) >= 0) n++;
  }
  if (gone > 0) {
    cJSON *x = cJSON_CreateObject();
    if (x) cJSON_AddNumberToObject(x, "gone", gone);
    jo_truncation_notice_ex(sink, CST_ID, "curated-streams", n, N_ROWS,
      "these curated cameras answered 404/410 (or IPCamLive no longer knows "
      "the alias): gone, so not emitted",
      "drop the rows from the curated table once they stay gone", x);
  }
  fprintf(stderr, "[%s] upserted %d of %d (checked %d, gone %d, unchecked %d)\n",
          CST_ID, n, N_ROWS, checked, gone, unchecked);
  return checked == 0 ? -1 : 0;
}

static const source_def cam_world_curated_streams_def = {
  .id = CST_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: curated operator webcams (Europe, OSIRIS lists)",
  .layer = "cameras", .category = "infrastructure", .type = "dataset",
  /* one liveness request per row: daily. */
  .update_interval_sec = 86400, .run = run,
  .url = "internal://curated-camera-streams-world",
  .description = "Hand-curated operator webcams and streams (Bulgaria, Greece, "
                 "Serbia, North Macedonia, Romania, Poland, Switzerland and "
                 "about a hundred Dutch harbour, beach and town cameras), each "
                 "checked for life on every run. Positions are curated or "
                 "geocoded from the caption, not the operator's.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_curated_streams_def)
