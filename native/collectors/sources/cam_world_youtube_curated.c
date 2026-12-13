/* cam_world_youtube_curated.c — the OSIRIS curated YouTube live cameras.
 *
 * One source for one PLATFORM (rule 5): every YouTube row of the OSIRIS
 * 'dataset' regions — middle-east, czechia, slovakia, germany, japan,
 * thailand, poland, spain, france, taiwan, denmark (src/app/api/cctv/<region>.ts,
 * MIT) and the YouTube rows of public-webcams.generated.ts (regions
 * public-webcams-nl, public-webcams-europe, public-webcams-rest; the
 * Americas list belongs to the Americas port and is not here).
 *
 * OSIRIS shipped these as a list and never asked YouTube anything. Here every
 * row is ASKED on every run, keylessly, and only what YouTube answers is
 * stored next to the curated label:
 *   - a video id   -> https://www.youtube.com/oembed?url=…watch?v=<id>
 *                     200: title, author_name, author_url, thumbnail_url
 *                     401/403: the video exists but its owner disabled
 *                     embedding — kept, `embeddable:false`
 *                     404/400: removed or private — not a camera any more,
 *                     not emitted, counted in-band
 *   - a channel    -> https://www.youtube.com/@<handle>/live?ucbcb=1 (the
 *     /live URL       channel's own live page; oEmbed answers 404 for it,
 *                     measured 2026-12-09). The page names the broadcast it
 *                     currently serves in <link rel="canonical"> and says
 *                     "isLiveNow"; og:title / og:image / ownerChannelName
 *                     are read as published. A channel with no broadcast
 *                     right now is still the operator's camera channel and
 *                     is kept with live_now:false. `ucbcb=1` is the
 *                     parameter YouTube's own EU consent redirect appends
 *                     (measured: the bare URL answers 302 to
 *                     consent.youtube.com, which redirects back with it).
 * A row YouTube did not answer (transport failure, 5xx) is kept and marked
 * `youtube_status:"unchecked"`; if NO row could be checked the run returns
 * -1 so the scheduler files a fetch failure (rule 1).
 *
 * POSITIONS ARE NOT THE OPERATORS'. OSIRIS pinned each stream by hand
 * (curated regions) or by an OpenStreetMap Nominatim lookup of its caption
 * (public-webcams), so every row is geo_uncertain with its provenance said.
 * Two OSIRIS middle-east rows were left out: "Israel Multi-Cam" and "Middle
 * East Multi-Cam" are multi-location streams OSIRIS pinned on a city centre /
 * a regional point — the same reason its own public-webcams generator drops
 * aggregator channels ("left out rather than pinned somewhere they are not").
 * One duplicate channel (@BennyBreman, listed twice) is read once.
 *
 * Rows generated from the stale clone's port of the OSIRIS lists
 * (server/src/world/cameras/regions/<region>.js) on 2026-12-09.
 *
 * Each camera -> camera_upsert(..., "youtube_curated"). */
#include "cam_world.inc"
#include "core/httpclient.h"
#include "lib/htmlparse.h"

#define YTC_ID "cam-youtube-curated"

typedef struct {
  const char *region, *cc;
  double lat, lon;
  const char *name, *city, *source;
  int kind;              /* 0 video id, 1 channel /live URL                 */
  const char *ref;
  const char *geo_provenance, *geo_precision;
} yt_row;

static const yt_row ROWS[] = {
  {"middle-east", "IL", 31.7767, 35.2345, "Jerusalem Western Wall", "Jerusalem", "YouTube Live", 0, "77akujLn4k8", "osiris-curated", "unverified"},
  {"middle-east", "LB", 33.8938, 35.5018, "Beirut Skyline Live", "Beirut", "YouTube Live", 0, "qJf4NqPKLjI", "osiris-curated", "unverified"},
  {"czechia", "CZ", 50.0878, 14.4205, "Prague - Old Town Square", "Prague", "YouTube Live", 0, "IFnbDmgP69Q", "osiris-curated", "unverified"},
  {"czechia", "CZ", 50.0865, 14.4114, "Prague - Charles Bridge", "Prague", "YouTube Live", 0, "tmlE1ct0cYk", "osiris-curated", "unverified"},
  {"czechia", "CZ", 50.09, 14.4, "Prague - City View", "Prague", "YouTube Live", 0, "sspBOJIrNzU", "osiris-curated", "unverified"},
  {"slovakia", "SK", 48.1486, 17.1077, "Bratislava - Old Town", "Bratislava", "YouTube Live", 0, "kYDIwCLGKL0", "osiris-curated", "unverified"},
  {"slovakia", "SK", 48.145, 17.1, "Bratislava - Danube River", "Bratislava", "YouTube Live", 0, "xFdvZ4eGzPg", "osiris-curated", "unverified"},
  {"germany", "DE", 52.52, 13.405, "Berlin - Alexanderplatz", "Berlin", "YouTube Live", 0, "IRqboacDNFg", "osiris-curated", "unverified"},
  {"germany", "DE", 48.1351, 11.582, "Munich - Marienplatz", "Munich", "YouTube Live", 0, "KxWuwC7R5kY", "osiris-curated", "unverified"},
  {"japan", "JP", 35.6595, 139.7005, "Shibuya Scramble Crossing", "Tokyo", "ANN News / YouTube", 0, "coYw-eVU0Ks", "osiris-curated", "unverified"},
  {"japan", "JP", 35.6586, 139.7454, "Tokyo Tower Live Cam", "Tokyo", "YouTube", 0, "cbJ03Xk_eLQ", "osiris-curated", "unverified"},
  {"japan", "JP", 35.3606, 138.7274, "Mt. Fuji Live", "Shizuoka/Yamanashi", "YouTube", 0, "5aLh8R2HqOQ", "osiris-curated", "unverified"},
  {"japan", "JP", 34.6687, 135.5013, "Dotonbori Live Cam", "Osaka", "YouTube", 0, "m6J9w94oBXY", "osiris-curated", "unverified"},
  {"japan", "JP", 35.6938, 139.7034, "Shinjuku Kabukicho Live", "Tokyo", "YouTube", 0, "gFRtAAmiFbE", "osiris-curated", "unverified"},
  {"japan", "JP", 35.6984, 139.7731, "Akihabara Electric Town", "Tokyo", "YouTube", 0, "HULqEi0RqXI", "osiris-curated", "unverified"},
  {"japan", "JP", 35.7101, 139.8107, "Tokyo Skytree Live", "Tokyo", "YouTube", 0, "xIp5F2D8vQ0", "osiris-curated", "unverified"},
  {"japan", "JP", 35.6717, 139.7649, "Ginza 4-Chome Crossing", "Tokyo", "YouTube", 0, "LYzCVlG6lkE", "osiris-curated", "unverified"},
  {"japan", "JP", 35.4437, 139.638, "Yokohama Port Live", "Yokohama", "YouTube", 0, "dN4HRiQnAn4", "osiris-curated", "unverified"},
  {"japan", "JP", 34.9949, 135.785, "Kyoto Arashiyama Bamboo Forest", "Kyoto", "YouTube", 0, "Op-lf2NRMzs", "osiris-curated", "unverified"},
  {"japan", "JP", 34.3955, 132.4536, "Hiroshima Peace Memorial", "Hiroshima", "YouTube", 0, "R6-G_4W5K_M", "osiris-curated", "unverified"},
  {"japan", "JP", 43.0588, 141.3563, "Sapporo Odori Park", "Sapporo", "YouTube", 0, "N7k3Q5rMZfM", "osiris-curated", "unverified"},
  {"japan", "JP", 26.3358, 127.6809, "Naha Kokusai Street", "Naha/Okinawa", "YouTube", 0, "cKTkCqVB00A", "osiris-curated", "unverified"},
  {"japan", "JP", 33.5898, 130.4017, "Fukuoka Hakata Station", "Fukuoka", "YouTube", 0, "xvN_GxkVjKs", "osiris-curated", "unverified"},
  {"japan", "JP", 35.1709, 136.8815, "Nagoya Station Area", "Nagoya", "YouTube", 0, "Oji-G0UhD9U", "osiris-curated", "unverified"},
  {"japan", "JP", 34.6851, 135.1956, "Kobe Harborland", "Kobe", "YouTube", 0, "3xGw0xQBN0s", "osiris-curated", "unverified"},
  {"japan", "JP", 35.7148, 139.7967, "Asakusa Senso-ji Temple", "Tokyo", "YouTube", 0, "Ic5FaEzh6h0", "osiris-curated", "unverified"},
  {"japan", "JP", 35.6279, 139.7742, "Tokyo Bay Waterfront", "Tokyo", "YouTube", 0, "Y9X1W8HBE4g", "osiris-curated", "unverified"},
  {"thailand", "TH", 13.7437, 100.5556, "Sukhumvit Soi 11 — Bangkok", "Bangkok", "The Real Samui Webcam", 0, "UemFRPrl1hk", "osiris-curated", "unverified"},
  {"thailand", "TH", 13.7396, 100.5601, "Sukhumvit Soi 19 — Bangkok", "Bangkok", "The Real Samui Webcam", 0, "Q71sLS8h9a4", "osiris-curated", "unverified"},
  {"thailand", "TH", 9.5071545, 99.9957562, "Chaweng — Soi Green Mango", "Ko Samui", "The Real Samui Webcam", 0, "DwKCna1mumk", "osiris-curated", "unverified"},
  {"thailand", "TH", 9.5071545, 99.9957562, "Chaweng — Soi Green Mango (Munchies)", "Ko Samui", "The Real Samui Webcam", 0, "yFgVmioYkys", "osiris-curated", "unverified"},
  {"thailand", "TH", 9.4700032, 100.0459763, "Lamai — Crystal Bay Beach", "Ko Samui", "The Real Samui Webcam", 0, "Fw9hgttWzIg", "osiris-curated", "unverified"},
  {"thailand", "TH", 9.7333, 99.9833, "Koh Phangan — Srithanu Beach", "Ko Phangan", "The Real Samui Webcam", 0, "MW3fisTCXRQ", "osiris-curated", "unverified"},
  {"poland", "PL", 54.352, 18.6466, "Gdansk - City View", "Gdansk", "YouTube Live", 0, "NZ_ZiHAx8Ic", "osiris-curated", "unverified"},
  {"spain", "ES", 41.38, 2.18, "Barcelona - Beach Area", "Barcelona", "YouTube Live", 0, "4DjwrvoTKwk", "osiris-curated", "unverified"},
  {"spain", "ES", 40.4168, -3.7038, "Madrid - Puerta del Sol", "Madrid", "YouTube Live", 0, "4CaHlfpGlAI", "osiris-curated", "unverified"},
  {"spain", "ES", 40.42, -3.7, "Madrid - Gran Via", "Madrid", "YouTube Live", 0, "LSPN10FbR3U", "osiris-curated", "unverified"},
  {"france", "FR", 48.8584, 2.2945, "Paris - Eiffel Tower Area", "Paris", "YouTube Live", 0, "UMuEooW0iAQ", "osiris-curated", "unverified"},
  {"france", "FR", 48.86, 2.33, "Paris - Louvre Area", "Paris", "YouTube Live", 0, "OzYp4NRZlwQ", "osiris-curated", "unverified"},
  {"france", "FR", 43.6961, 7.2717, "Nice - Promenade des Anglais", "Nice", "YouTube Live", 0, "YAdNYoRY0Cw", "osiris-curated", "unverified"},
  {"france", "FR", 43.7, 7.26, "Nice - City View", "Nice", "YouTube Live", 0, "asO_10T0k2k", "osiris-curated", "unverified"},
  {"taiwan", "TW", 25.033, 121.5654, "Taipei 101 Live", "Taipei", "YouTube", 0, "rL5YKnxBudA", "osiris-curated", "unverified"},
  {"taiwan", "TW", 25.0422, 121.5079, "Ximending Walking District", "Taipei", "YouTube", 0, "W3A3gCqj7bY", "osiris-curated", "unverified"},
  {"taiwan", "TW", 22.6142, 120.2843, "Kaohsiung Harbor Live", "Kaohsiung", "YouTube", 0, "PdX18mxuYRE", "osiris-curated", "unverified"},
  {"taiwan", "TW", 25.1291, 121.7423, "Keelung Harbor", "Keelung", "YouTube", 0, "SX90gCtF3bY", "osiris-curated", "unverified"},
  {"public-webcams-nl", "NL", 52.632985, 4.713607, "IJsbaan De Meent", "Alkmaar", "Public Webcam", 1, "https://www.youtube.com/@demeent7646/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.600854, 4.817099, "Kijk in het Egelhuisje", "Alkmaar", "Public Webcam", 1, "https://www.youtube.com/@b-ry87/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.600854, 4.817099, "Tennisclub Alkmaar", "Alkmaar", "Public Webcam", 1, "https://www.youtube.com/@tcalkmaar6845/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.334776, 5.206401, "Windsurfvereniging Almere-Centraal", "Almere", "Public Webcam", 1, "https://www.youtube.com/@windsurfverenigingalmerece2705/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.406347, 5.74825, "Wagenborg Terminal Nes", "Ameland", "Public Webcam", 1, "https://www.youtube.com/@wagenborgpassagiersdienste5155/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.406347, 5.74825, "Webcams VVV-Ameland", "Ameland", "Public Webcam", 1, "https://www.youtube.com/@VVVAmeland/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.149526, 5.344989, "Dierenpark Amersfoort", "Amersfoort", "Public Webcam", 1, "https://www.youtube.com/@dpamersfoort/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.16377, 5.408885, "Spoorzicht met Mo (Railcam)", "Amersfoort", "Public Webcam", 1, "https://www.youtube.com/@Mo_online/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.37308, 4.892453, "BIO IJ-cam", "Amsterdam", "Public Webcam", 1, "https://www.youtube.com/@BiO_NL/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.373145, 4.891336, "De Dam", "Amsterdam", "Public Webcam", 1, "https://www.youtube.com/@Now4Rent/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.365706, 4.904975, "Holocaust Namenmonument Nederland", "Amsterdam", "Public Webcam", 1, "https://www.youtube.com/@holocaustnamenmonumentnede7728/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.37308, 4.892453, "IJ vanaf Mövenpick Hotel", "Amsterdam", "Public Webcam", 1, "https://www.youtube.com/@moevenpickamsterdam/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.179574, 5.930078, "Peregrine Falcon NL", "Apeldoorn", "Public Webcam", 1, "https://www.youtube.com/@PeregrineFalconNL/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.984257, 5.910857, "Slechtvalken Eusebiuskerk", "Arnhem", "Public Webcam", 1, "https://www.youtube.com/@Eusebius_Arnhem/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.171507, 5.645439, "Volvo Klassiekers", "Barneveld", "Public Webcam", 1, "https://www.youtube.com/@VolvoKlassiekers/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.311517, 4.638276, "PixLife (Test camera)", "Brouwersdam", "Public Webcam", 0, "KjK02QIm4ZI", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.311517, 4.638276, "Webcam Pooltje", "Brouwersdam", "Public Webcam", 1, "https://www.youtube.com/@brouwersdamcam321/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.925993, 4.570051, "Abram van Rijckevorselweg", "Capelle aan den IJssel", "Public Webcam", 1, "https://www.youtube.com/@AxisExperienceCenterTheNetherl/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.549674, 4.669619, "Strandpaviljoen Zeezicht", "Castricum", "Public Webcam", 1, "https://www.youtube.com/@Livestreamaanzee/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.511784, 6.256637, "Modelvliegclub Friendship", "Dalfsen", "Public Webcam", 1, "https://www.youtube.com/@BennyBreman/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.540329, 5.708906, "Hans Natuurkanaal", "De Mortel", "Public Webcam", 1, "https://www.youtube.com/@hansnatuurkanaal/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.079984, 4.311346, "Voetbal- en Cricketvereniging Quick", "Den Haag", "Public Webcam", 1, "https://www.youtube.com/@hv_cvquick/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.079984, 4.311346, "Vreugdevuur Duindorp", "Den Haag", "Public Webcam", 1, "https://www.youtube.com/@duindorpvreugdevuurnl/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.563214, 3.496728, "Strandpaviljoen Oase", "Domburg", "Public Webcam", 1, "https://www.youtube.com/@OaseDomburg-ry5ct/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.642893, 4.957877, "IJsbaan en meer", "Dongen", "Public Webcam", 1, "https://www.youtube.com/@DongenWebcam/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.768955, 4.686789, "Drierivierenpunt", "Dordrecht", "Public Webcam", 1, "https://www.youtube.com/@wvthoog/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.768955, 4.686789, "Weercam DordrechtNu", "Dordrecht", "Public Webcam", 1, "https://www.youtube.com/@DordrechtNu/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.61753, 4.622114, "Pompplein", "Egmond aan Zee", "Public Webcam", 1, "https://www.youtube.com/@egmondaanzee/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.447702, 5.835504, "Jufferenstraat (Museum Elburg)", "Elburg", "Public Webcam", 1, "https://www.youtube.com/@gemeente_elburg/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.448474, 5.833834, "Vischmarkt", "Elburg", "Public Webcam", 1, "https://www.youtube.com/@LocoMediaGroep/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.558983, 5.686459, "Vogelwerkgroep (Slechtvalk)", "Gemert", "Public Webcam", 1, "https://www.youtube.com/@VogelwerkgroepGemert/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.394355, 3.487611, "Strandcamping Groede", "Groede", "Public Webcam", 1, "https://www.youtube.com/@StrandcampingGroede/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.219065, 6.568008, "Gasunie Slechtvalk webcam", "Groningen", "Public Webcam", 1, "https://www.youtube.com/@GasunieSlechtvalk/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.219065, 6.568008, "Stationsweg/Groninger Museum", "Groningen", "Public Webcam", 1, "https://www.youtube.com/@Bouwwebcam/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.217221, 6.564877, "Vismarkt", "Groningen", "Public Webcam", 1, "https://www.youtube.com/@VismarktGroningenWebcam/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.156458, 6.740239, "IJschclub Haaksbergen", "Haaksbergen", "Public Webcam", 1, "https://www.youtube.com/@ijschclubhaaksbergen4445/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.826723, 5.12968, "Ooievaars (TV Buitengewoon)", "Herwijnen", "Public Webcam", 1, "https://www.youtube.com/@tvbuitengewoon/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.971745, 4.128577, "Nieuwe Waterweg", "Hoek van Holland", "Public Webcam", 1, "https://www.youtube.com/@port-of-rotterdam/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.93835, 5.939377, "Marktplein", "Huissen", "Public Webcam", 1, "https://www.youtube.com/@omroeplw/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.457414, 4.611621, "Tata Steel via Frisse Wind Nu", "IJmuiden", "Public Webcam", 1, "https://www.youtube.com/@frissewindnu/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.457414, 4.611621, "Tennisvereniging Heerenduinen", "IJmuiden", "Public Webcam", 1, "https://www.youtube.com/@Heerenduinen/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.457414, 4.611621, "Webcam KVSA & SHIPM8.com", "IJmuiden", "Public Webcam", 1, "https://www.youtube.com/@shipm8/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.024638, 5.045879, "Kerstboom Gerbrandytoren", "IJsselstein", "Public Webcam", 1, "https://www.youtube.com/@livechristmastree/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.024638, 5.045879, "Ooievaarsnest", "IJsselstein", "Public Webcam", 1, "https://www.youtube.com/@terbergtotaalinstallaties8183/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.892318, 4.755502, "IJsclub", "Julianadorp", "Public Webcam", 1, "https://www.youtube.com/@ijsclubjulianadorp421/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.204898, 4.396598, "Bed and Breakfast Aan Strand", "Katwijk aan Zee", "Public Webcam", 1, "https://www.youtube.com/@aan-strand/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 50.874909, 6.059385, "Gaia Zoo Livestream", "Kerkrade", "Public Webcam", 1, "https://www.youtube.com/@GaiaZOO/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.228982, 3.970228, "Alpaca World", "Koewacht", "Public Webcam", 1, "https://www.youtube.com/@Alpaca-World/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.151351, 5.66315, "Imkerij De Valksche Bijenhof", "Kootwijkerbroek", "Public Webcam", 1, "https://www.youtube.com/@honingonline-NL/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.200594, 5.791855, "De Oldehove Toren", "Leeuwarden", "Public Webcam", 1, "https://www.youtube.com/@TresoarBoterhoek1/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.199534, 5.794063, "Wilhelminaplein", "Leeuwarden", "Public Webcam", 1, "https://www.youtube.com/@Webcamsinbeeld/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.159475, 4.490884, "Onder water", "Leiden", "Public Webcam", 1, "https://www.youtube.com/@CanalCamLeiden/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.844486, 5.709914, "Rondkijken Lemmer e.o.", "Lemmer", "Public Webcam", 1, "https://www.youtube.com/@webcamlemmer4841/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.202599, 5.090563, "De Heeren van Loosdrecht", "Loosdrecht", "Public Webcam", 1, "https://www.youtube.com/@heerenvanloosdrecht207/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.202599, 5.090563, "Watersport Vereniging De Vrijbuiter", "Loosdrecht", "Public Webcam", 1, "https://www.youtube.com/@GWVdeVrijbuiter/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.926667, 4.244001, "Zeesleper Elbe", "Maassluis", "Public Webcam", 1, "https://www.youtube.com/@zeesleper-elbe/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 50.851244, 5.690977, "Andr&#233 Rieu - Vrijthof", "Maastricht", "Public Webcam", 1, "https://www.youtube.com/@andrerieu/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.234714, 6.494985, "Han Bouwmeester Natuurfotografie", "Markelo", "Public Webcam", 1, "https://www.youtube.com/@Enjoywildlife/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.863721, 5.283424, "Werk Zuidwestboog (ProRail)", "Meteren", "Public Webcam", 1, "https://www.youtube.com/@prorail/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.499678, 3.613737, "Station (Piet Voscam)", "Middelburg", "Public Webcam", 1, "https://www.youtube.com/@fayard-mdb/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.467067, 5.634656, "Rail Cam NL", "Mierlo-Hout", "Public Webcam", 1, "https://www.youtube.com/@MarioRailcamNL/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.632238, 4.863042, "IJsmarkt Oosterhout", "Oosterhout", "Public Webcam", 1, "https://www.youtube.com/@VDS-LIVE/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.565452, 3.550904, "Overzicht vanaf de Kerk (1)", "Oostkapelle", "Public Webcam", 1, "https://www.youtube.com/@ondernemersnatuurlijkoostk4512/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.565452, 3.550904, "Overzicht vanaf de Kerk (2)", "Oostkapelle", "Public Webcam", 1, "https://www.youtube.com/@ondernemersnatuurlijkeoost5965/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.368139, 5.179099, "Hoge Veluwe wildcamera", "Otterloo", "Public Webcam", 1, "https://www.youtube.com/@hogeveluwe/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.768597, 4.662609, "Strand bij Reddingsbrigade Petten", "Petten", "Public Webcam", 1, "https://www.youtube.com/@reddingsbrigadepetten148/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.502479, 4.961483, "Milieustraat Purmerend", "Purmerend", "Public Webcam", 1, "https://www.youtube.com/@GemeentePurmerend0299/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.056646, 4.739748, "Windsurf Club Reeuwijk", "Reeuwijk", "Public Webcam", 1, "https://www.youtube.com/@wscr/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.739661, 3.778939, "Camping Duinhoeve", "Renesse", "Public Webcam", 1, "https://www.youtube.com/@campingduinhoeverenesse6838/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.983111, 5.980089, "Knooppunt Velperbroek", "Rheden", "Public Webcam", 1, "https://www.youtube.com/@studiorhedenonline/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.19339, 5.988265, "Toren7 Webcam vanaf de ECI", "Roermond", "Public Webcam", 1, "https://www.youtube.com/@toren7roermond-tvtoren647/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.19339, 5.988265, "Webcam Toren 7", "Roermond", "Public Webcam", 1, "https://www.youtube.com/@Toren7-IT/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.924442, 4.47775, "Hotel Chicago (Bouwcam)", "Rotterdam", "Public Webcam", 1, "https://www.youtube.com/@westcordvideo/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.924442, 4.47775, "KPN LED-wall / Erasmusbrug", "Rotterdam", "Public Webcam", 1, "https://www.youtube.com/@RotterdamMakeItHappen/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.924442, 4.47775, "Ontwikkeling Rijnhaven", "Rotterdam", "Public Webcam", 1, "https://www.youtube.com/@GemeenteRotterdam/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.106745, 4.273694, "Strandpaviljoen Aloha Surf and Food", "Scheveningen", "Public Webcam", 1, "https://www.youtube.com/@AlohaSurf/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.308039, 4.762198, "Joe Adam Planespotting", "Schiphol", "Public Webcam", 1, "https://www.youtube.com/@JoeAdamChannel/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.308039, 4.762198, "Planespotting AMS Live", "Schiphol", "Public Webcam", 1, "https://www.youtube.com/@AMSLIVE/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.033548, 5.661103, "Terrassen Marktstraat", "Sneek", "Public Webcam", 1, "https://www.youtube.com/@sneekismeer2914/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.78955, 6.121048, "De Markt (reuzenrad)", "Steenwijk", "Public Webcam", 1, "https://www.youtube.com/@SteenwijkerlandTV/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.281687, 6.099803, "Bosgoed Animal Paradise", "Terwolde", "Public Webcam", 1, "https://www.youtube.com/@mauritsbosgoed/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "De Koog - Dikke Zeehond", "Texel", "Public Webcam", 0, "f_CtUNq1FR0", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Dierenopvang Woody's", "Texel", "Public Webcam", 0, "NF6DzpvWWUU", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Haven van Oudeschild", "Texel", "Public Webcam", 0, "NYGtSbvt6d0", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Kattenopvang Woody's", "Texel", "Public Webcam", 0, "lpp-rJg0uAg", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Landschap De Hoge Berg", "Texel", "Public Webcam", 1, "https://www.youtube.com/@Texelinformatie/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Natuur Waal en Burg", "Texel", "Public Webcam", 0, "fwwiABdfa_A", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Onderwatercam Ecomare", "Texel", "Public Webcam", 0, "T0xCKL_IXgk", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Paal 33 / Kaap Noord", "Texel", "Public Webcam", 0, "Gq8dWezdEX8", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Paracentrum Texel/Tessel Air", "Texel", "Public Webcam", 0, "dqdWrnj_mvI", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Rondkijken bij Paal 17", "Texel", "Public Webcam", 0, "Hq2Qbcuph4w", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Rondkijken bij Paal 9", "Texel", "Public Webcam", 0, "YIefLlsHUVQ", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Rondkijken op de golfbaan", "Texel", "Public Webcam", 0, "jKcaVPyz2ac", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.041532, 4.795349, "Schapenboerderij Texel", "Texel", "Public Webcam", 0, "0KAaRLr6d2M", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Strand/Duinen bij De Koog", "Texel", "Public Webcam", 0, "Di4WiSTX1oY", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Strandpaviljoen Club 17", "Texel", "Public Webcam", 0, "JHSeVkq5ikE", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Vogel informatiecentrum", "Texel", "Public Webcam", 0, "W8EUPeueZjw", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Vuurtoren / Restaurant RJ", "Texel", "Public Webcam", 1, "https://www.youtube.com/@Texel-Informatie/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.076785, 4.905757, "Zeehondenbassin Ecomare (2)", "Texel", "Public Webcam", 0, "YLScvmJDY2o", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.238308, 6.100714, "DutchRadar ADS-B and MLAT", "Twello", "Public Webcam", 1, "https://www.youtube.com/@dutchradar/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.530323, 4.709037, "Weathercam", "Uitgeest", "Public Webcam", 1, "https://www.youtube.com/@weathercamuitgeest/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.665452, 5.598789, "Webcams Haven", "Urk", "Public Webcam", 1, "https://www.youtube.com/@alphatech-n5j/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.823471, 5.367991, "Pleisterplaats De Bol", "Varik", "Public Webcam", 1, "https://www.youtube.com/@TorenvanVarik/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.988992, 5.093918, "Ooievaars Stadhuis", "Vianen", "Public Webcam", 1, "https://www.youtube.com/@5heerenlanden/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 53.202995, 4.994913, "Vanaf Hotel Zeezicht", "Vlieland", "Public Webcam", 1, "https://www.youtube.com/@ZeezichtVlieland/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.448093, 3.569799, "MaritiemStream Vlissingen", "Vlissingen", "Public Webcam", 1, "https://www.youtube.com/@maritiemstream/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.448093, 3.569799, "Strandpaviljoen Pier 7", "Vlissingen", "Public Webcam", 1, "https://www.youtube.com/@Pier7Vlissingen/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.448093, 3.569799, "Westerschelde bij de Oranjemolen", "Vlissingen", "Public Webcam", 1, "https://www.youtube.com/@johnvlissingenwebcam2437/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.975027, 4.822489, "Ooievaarsnest (Dick Bakker)", "Vlist", "Public Webcam", 1, "https://www.youtube.com/@dickbakker1128/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.496376, 5.068274, "De Dijk van links naar rechts v.v.", "Volendam", "Public Webcam", 1, "https://www.youtube.com/@DeDijkVolendam/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.576602, 3.616578, "Strandhotel Duinoord", "Vrouwenpolder", "Public Webcam", 1, "https://www.youtube.com/@strandhotelduinoord5815/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.044331, 4.655853, "Be Fair Tennis", "Waddinxveen", "Public Webcam", 1, "https://www.youtube.com/@WebCamNL_LIVE1/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 51.529331, 3.440786, "Bij Melis Seafood", "Westkapelle", "Public Webcam", 1, "https://www.youtube.com/@toineschepens9091/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.085926, 4.883294, "IJsbaan Woerden Live", "Woerden", "Public Webcam", 1, "https://www.youtube.com/@ttswoerden/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.389471, 4.542885, "Circuit Zandvoort", "Zandvoort", "Public Webcam", 1, "https://www.youtube.com/@CircuitZandvoortOfficial/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.371984, 4.530221, "NS Station (vast)", "Zandvoort", "Public Webcam", 1, "https://www.youtube.com/@livefeedzandvoort/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.371984, 4.530221, "Webcam De Zeemeermin", "Zandvoort", "Public Webcam", 1, "https://www.youtube.com/@live.webcams.zandvoort/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.345119, 5.458077, "Vanaf windturbine (ADW-10)", "Zeewolde", "Public Webcam", 1, "https://www.youtube.com/@ADW-10/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-nl", "NL", 52.345119, 5.458077, "Vanaf windturbine (Skipper-93)", "Zeewolde", "Public Webcam", 1, "https://www.youtube.com/@Skipper-93/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "BE", 51.148382, 3.944247, "Webcams Lokeren", "Lokeren", "Public Webcam", 1, "https://www.youtube.com/@webcamslokeren8246/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "BE", 51.164795, 4.139022, "Stadhuis Sint-Niklaas", "Stadhuis Sint-Niklaas", "Public Webcam", 1, "https://www.youtube.com/@WebcamstadhuisSint-Niklaas/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "BE", 51.358006, 3.345686, "Zwin Natuurpark", "Zwin", "Public Webcam", 1, "https://www.youtube.com/@ZwinNatuurPark/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "HR", 43.173941, 16.556516, "Island of Hvar Live", "Hvar", "Public Webcam", 1, "https://www.youtube.com/@HvarLive/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "EE", 59.437242, 24.757269, "360Pano Tallinn", "Tallinn", "Public Webcam", 1, "https://www.youtube.com/@360panoEu/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "FI", 66.578928, 26.010825, "Apukka Aurora Cam", "Apukka", "Public Webcam", 1, "https://www.youtube.com/@apukkaresortrovaniemi/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "FI", 60.16662, 24.943541, "Port of Helsinki", "Helsinki", "Public Webcam", 1, "https://www.youtube.com/@PortOfHelsinki/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "FI", 62.892463, 27.67836, "Muikku LIVE - Kuopion Tori", "Kuopio", "Public Webcam", 1, "https://www.youtube.com/@kuopiontori6316/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "FI", 67.784406, 24.855729, "Levi Ski Resort", "Levi", "Public Webcam", 1, "https://www.youtube.com/@LeviSkiResort/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "FI", 66.502554, 25.730391, "City of Rovaniemi", "Rovaniemi", "Public Webcam", 1, "https://www.youtube.com/@CityofRovaniemi/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "DE", 53.07582, 8.807165, "Visit Bremen", "Bremen", "Public Webcam", 1, "https://www.youtube.com/@visitbremen/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "DE", 51.152565, 11.809919, "Stadt Naumburg", "Naumburg (Saale)", "Public Webcam", 1, "https://www.youtube.com/@stadtnaumburg7037/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "DE", 51.758124, 6.39566, "De Rijn bij Stadt Rees", "Rees", "Public Webcam", 1, "https://www.youtube.com/@stadtrees5435/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "IE", 53.35277, -6.224512, "Havenbeelden Dublin", "Dublin Port", "Public Webcam", 1, "https://www.youtube.com/@dublinportco/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "IE", 53.345496, -6.263114, "Temple Bar Dublin", "Temple Bar", "Public Webcam", 0, "u4UZ4UvZXrg", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "IT", 45.437191, 12.33459, "I Love You Venice", "Venezia", "Public Webcam", 1, "https://www.youtube.com/@ILoveYouVenice/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "NO", 69.727148, 30.044897, "Sør-Varanger Kirkenes", "Kirkenes", "Public Webcam", 1, "https://www.youtube.com/@sr-varangerkommune5151/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "NO", 71.169951, 25.785889, "NorthCape Seafishing", "Nordkapp", "Public Webcam", 1, "https://www.youtube.com/@Nordkapp_Havfiske/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "PT", 32.698962, -16.773031, "Madeira Airport Live", "Aeroporto da Madeira", "Public Webcam", 1, "https://www.youtube.com/@madeiraairportlive/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "PT", 38.780998, -9.131861, "Lisbon Airport Wings", "Aeroporto Humberto Delgado", "Public Webcam", 1, "https://www.youtube.com/@AirportWingsLisbon/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "PT", 32.64965, -16.908678, "Madeira Web Live", "Funchal", "Public Webcam", 1, "https://www.youtube.com/@MadeiraWebLive/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "SI", 46.450212, 13.843405, "Kransjka Gora", "Kranjska Gora", "Public Webcam", 1, "https://www.youtube.com/@KranjskaGoraSi/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "ES", 28.967112, -13.554615, "Lanzarote webcam", "Arrecife", "Public Webcam", 1, "https://www.youtube.com/@LanzaroteWebcam/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "ES", 38.540625, -0.129093, "Benicam Benidorm webcam", "Benidorm", "Public Webcam", 1, "https://www.youtube.com/@benicam/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "ES", 38.540625, -0.129093, "Benidorm Live", "Benidorm", "Public Webcam", 1, "https://www.youtube.com/@LiveFromSpain/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "ES", 38.579101, -0.065326, "Camping Cap-Blanch", "Cap Blanch", "Public Webcam", 1, "https://www.youtube.com/@Campingcapblanch25/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "ES", 41.979301, 2.819944, "Asafegi Girona Centre", "Girona", "Public Webcam", 1, "https://www.youtube.com/@asafecg/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "ES", 28.128869, -15.434902, "Gran Canaria Live", "Las Palmas de Gran Canaria", "Public Webcam", 1, "https://www.youtube.com/@grancanarialive/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "ES", 28.091038, -17.111008, "WifiGomera", "San Sebastián de la Gomera", "Public Webcam", 1, "https://www.youtube.com/@wifigomera4723/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "CH", 47.558108, 7.587826, "Vanaf Hotel Hecht Basel", "Basel", "Public Webcam", 1, "https://www.youtube.com/@HotelHecht/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "CH", 47.052144, 8.305812, "Luzern live", "Luzern", "Public Webcam", 1, "https://www.youtube.com/@Tele1AG/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "CH", 47.678362, 8.614871, "Watervallen Schaffhausen", "Rheinfall", "Public Webcam", 1, "https://www.youtube.com/@schaffhauserland/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "CH", 47.378101, 8.539364, "Zürich Hauptbahnhof", "Zürich Hauptbahnhof", "Public Webcam", 1, "https://www.youtube.com/@davidgubler7698/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "GB", 51.795551, -3.996828, "Ammanford (Wales)", "Ammanford", "Public Webcam", 1, "https://www.youtube.com/@roger5807/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "GB", 51.780369, -5.102378, "Pembrokeshire Broad Haven", "Broad Haven", "Public Webcam", 1, "https://www.youtube.com/@havensports1991/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "GB", 50.763318, -1.298519, "Solent Ships", "Cowes", "Public Webcam", 1, "https://www.youtube.com/@SolentShips/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "GB", 50.713206, -2.437123, "Dorset Council", "Dorchester", "Public Webcam", 1, "https://www.youtube.com/@DorsetCouncilUK/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "GB", 50.671048, -1.332711, "Isle of Wight", "Isle of Wight", "Public Webcam", 1, "https://www.youtube.com/@IsleofWightcom/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "GB", 53.350342, -2.280369, "Manchester Airport", "Manchester Airport", "Public Webcam", 1, "https://www.youtube.com/@ThinkPlanes/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "GB", 51.75485, -1.254134, "Oxford Martin School", "Oxford Martin School", "Public Webcam", 1, "https://www.youtube.com/@OxMartinSchool/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "GB", 54.245659, -0.776563, "North Yorkshire Moors Railway", "Pickering", "Public Webcam", 1, "https://www.youtube.com/@NYMR/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "GB", 50.593879, -4.829989, "Port isaac (Cornwall)", "Port Isaac", "Public Webcam", 1, "https://www.youtube.com/@OldSchoolPortIsaac/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-europe", "VA", 41.902235, 12.457357, "Sint Pieterplein", "Piazza San Pietro", "Public Webcam", 1, "https://www.youtube.com/@VaticanNewsEN/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-rest", "AU", -33.869844, 151.208285, "Sydney Live Camera", "Sydney", "Public Webcam", 1, "https://www.youtube.com/@sydneylivecamera/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-rest", "JP", 35.693763, 139.703632, "Tokyo Shinjuku Live", "Shinjuku", "Public Webcam", 1, "https://www.youtube.com/@livetokyoshinjukulivech5482/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-rest", "PH", 7.064831, 125.608062, "Agdao, Davao City", "Davao City", "Public Webcam", 1, "https://www.youtube.com/@JazBazPhilippines/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-rest", "RU", 60.714549, 114.917212, "Lensk LR", "Lensk", "Public Webcam", 1, "https://www.youtube.com/@LenskLR/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-rest", "RU", 59.960674, 30.158655, "Mobotix St. Petersburg", "Sankt-Peterburg", "Public Webcam", 1, "https://www.youtube.com/@msbud2/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-rest", "KR", 37.654, 127.0567, "Healing Nowon Live", "Nowon-gu", "Public Webcam", 1, "https://www.youtube.com/@healinglivenowon7260/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-rest", "TW", 24.992999, 121.301, "Taoyuan Travel", "Taoyuan", "Public Webcam", 1, "https://www.youtube.com/@TaoyuanTravel/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-rest", "TH", 9.507155, 99.995756, "The Real Samui Webcams", "Ko Samui", "Public Webcam", 1, "https://www.youtube.com/@TheRealSamuiWebcam/live", "osiris-nominatim", "place-name geocode"},
  {"public-webcams-rest", "TH", 12.936692, 100.8865, "Soi Buakhao, Pattaya Live", "Pattaya", "Public Webcam", 1, "https://www.youtube.com/@ismannen/live", "osiris-nominatim", "place-name geocode"},
  {"denmark", "DK", 56.1383, 10.2152, "Marselisborg Harbour", "Aarhus", "Marselisborg Havn", 0, "A0PygHPx6mA", "osiris-curated", "unverified"},
  {"denmark", "DK", 54.933, 10.8332, "Spodsbjerg Harbour, looking east", "Spodsbjerg", "Spodsbjerg Turistbådehavn", 0, "6qf7ufSRWCo", "osiris-curated", "unverified"},
  {"denmark", "DK", 54.9328, 10.833, "Spodsbjerg Harbour, looking south", "Spodsbjerg", "Spodsbjerg Turistbådehavn", 0, "lxwk6CTEHZQ", "osiris-curated", "unverified"},
  {"denmark", "DK", 56.0497, 8.1036, "Lyngvig Lighthouse", "Hvide Sande", "Ringkøbing Fjord Museer", 0, "5Z6Nhw6USVw", "osiris-curated", "unverified"},
};
#define N_ROWS ((int)(sizeof ROWS / sizeof *ROWS))

/* GET, returning the status (0 = no answer) and the body (caller frees). */
static long yt_get(http_client *http, const char *url, char **body) {
  http_response r = {0};
  *body = NULL;
  int rc = http_request(http, "GET", url, NULL, NULL, 0, 20000, 1, &r);
  long st = (rc == 0) ? r.status : 0;
  if (st >= 200 && st < 300) { *body = r.body; r.body = NULL; }
  http_response_free(&r);
  return st;
}

/* Minimal HTML entity decode in place (the few YouTube emits in attributes). */
static void yt_unescape(char *s) {
  char *w = s;
  for (const char *p = s; *p;) {
    if (*p == '&') {
      if (!strncmp(p, "&amp;", 5))  { *w++ = '&';  p += 5; continue; }
      if (!strncmp(p, "&quot;", 6)) { *w++ = '"';  p += 6; continue; }
      if (!strncmp(p, "&#39;", 5))  { *w++ = '\''; p += 5; continue; }
      if (!strncmp(p, "&lt;", 4))   { *w++ = '<';  p += 4; continue; }
      if (!strncmp(p, "&gt;", 4))   { *w++ = '>';  p += 4; continue; }
    }
    *w++ = *p++;
  }
  *w = 0;
}

/* content="…" of <meta property="<prop>" …>. */
static int yt_meta(const char *html, const char *prop, char *out, size_t n) {
  char pat[96];
  snprintf(pat, sizeof pat, "<meta property=\"%s\"", prop);
  const char *p = strstr(html, pat);
  out[0] = 0;
  if (!p || !html_attr(p, "content", out, n)) return 0;
  yt_unescape(out);
  return out[0] != 0;
}

/* The JSON string value after `"key":"` (no escapes decoded beyond \"). */
static int yt_jstr(const char *html, const char *key, char *out, size_t n) {
  char pat[96];
  snprintf(pat, sizeof pat, "\"%s\":\"", key);
  const char *p = strstr(html, pat);
  out[0] = 0;
  if (!p) return 0;
  p += strlen(pat);
  size_t i = 0;
  for (; *p && *p != '"' && i + 1 < n; p++) {
    if (*p == '\\' && p[1]) p++;
    out[i++] = *p;
  }
  out[i] = 0;
  return i > 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int n = 0, checked = 0, gone = 0, unchecked = 0;
  for (int i = 0; i < N_ROWS; i++) {
    const yt_row *r = &ROWS[i];
    char url[512], embed[160], q[600], title[512], author[256], author_url[512],
         thumb[512], live_id[32], statbuf[24];
    title[0] = author[0] = author_url[0] = thumb[0] = live_id[0] = embed[0] = 0;
    int embeddable = -1, live_now = -1;
    char *body = NULL;
    long st;
    if (r->kind == 0) {
      snprintf(url, sizeof url, "https://www.youtube.com/watch?v=%s", r->ref);
      snprintf(embed, sizeof embed, "https://www.youtube.com/embed/%s", r->ref);
      snprintf(q, sizeof q,
               "https://www.youtube.com/oembed?url=https://www.youtube.com/"
               "watch?v=%s&format=json", r->ref);
      st = yt_get(ctx->http, q, &body);
      if (st >= 200 && st < 300) {
        cJSON *j = body ? cJSON_Parse(body) : NULL;
        if (!j) st = 0;               /* a 2xx that is not oEmbed: unchecked */
        else {
          const char *v;
          if ((v = jo_sv(j, "title")))         snprintf(title, sizeof title, "%s", v);
          if ((v = jo_sv(j, "author_name")))   snprintf(author, sizeof author, "%s", v);
          if ((v = jo_sv(j, "author_url")))    snprintf(author_url, sizeof author_url, "%s", v);
          if ((v = jo_sv(j, "thumbnail_url"))) snprintf(thumb, sizeof thumb, "%s", v);
          embeddable = 1;
          cJSON_Delete(j);
        }
      } else if (st == 401 || st == 403) {
        embeddable = 0;
      }
    } else {
      snprintf(url, sizeof url, "%s", r->ref);
      snprintf(q, sizeof q, "%s?ucbcb=1", r->ref);
      st = yt_get(ctx->http, q, &body);
      if (st >= 200 && st < 300) {
        if (!body || !strstr(body, "<link rel=\"canonical\"")) st = 0;
        else {
          const char *c = strstr(body, "<link rel=\"canonical\" href=\"https://www.youtube.com/watch?v=");
          if (c) {
            c += strlen("<link rel=\"canonical\" href=\"https://www.youtube.com/watch?v=");
            size_t k = 0;
            while (c[k] && c[k] != '"' && c[k] != '&' && k + 1 < sizeof live_id) {
              live_id[k] = c[k]; k++;
            }
            live_id[k] = 0;
          }
          live_now = (live_id[0] && strstr(body, "\"isLiveNow\":true")) ? 1 : 0;
          yt_meta(body, "og:title", title, sizeof title);
          yt_meta(body, "og:image", thumb, sizeof thumb);
          yt_jstr(body, "ownerChannelName", author, sizeof author);
          if (live_id[0])
            snprintf(embed, sizeof embed, "https://www.youtube.com/embed/%s", live_id);
        }
      }
    }
    free(body);
    if (st == 404 || st == 400 || st == 410) { checked++; gone++; continue; }
    if (st == 0 || st >= 500) unchecked++;
    else checked++;
    snprintf(statbuf, sizeof statbuf, "%ld", st);

    cam_kv more[12];
    int m = 0;
    memset(more, 0, sizeof more);
#define YS(key, val) do { const char *yv_ = (val); if (yv_ && *yv_) { more[m].k = (key); more[m].sv = yv_; m++; } } while (0)
    YS("youtube_title", title);
    YS("youtube_channel", author);
    YS("youtube_channel_url", author_url);
    YS("thumbnail_url", thumb);
    YS("youtube_live_video_id", live_id);
    YS("city", r->city);
    YS("listed_by", r->source);
    more[m].k = "youtube_status";
    more[m].sv = (st == 0 || st >= 500) ? "unchecked" : statbuf; m++;
#undef YS
    if (embeddable >= 0) { more[m].k = "embeddable"; more[m].is_bool = 1; more[m].bv = embeddable; m++; }
    if (live_now >= 0)   { more[m].k = "live_now";   more[m].is_bool = 1; more[m].bv = live_now;   m++; }

    camw_cam c = {
      .lat = r->lat, .lon = r->lon, .name = r->name,
      .camera_type = "youtube_live", .country = r->cc,
      .url = url, .stream_url = embed[0] ? embed : NULL,
      .operator_ = author[0] ? author : NULL, .region = r->region,
      .camera_id = r->ref,
      .geo_provenance = r->geo_provenance, .geo_precision = r->geo_precision,
      .geo_uncertain = 1, .more = more, .nmore = m,
    };
    if (camw_upsert(ctx, sink, "youtube_curated", &c) >= 0) n++;
  }
  if (gone > 0) {
    cJSON *x = cJSON_CreateObject();
    if (x) cJSON_AddNumberToObject(x, "removed_or_private", gone);
    jo_truncation_notice_ex(sink, YTC_ID, "youtube", n, N_ROWS,
      "YouTube answered 404/400 for these curated videos or channels: removed "
      "or private, so they are no longer cameras and were not emitted",
      "drop the rows from the curated table once they stay gone", x);
  }
  fprintf(stderr, "[%s] upserted %d of %d (checked %d, gone %d, unchecked %d)\n",
          YTC_ID, n, N_ROWS, checked, gone, unchecked);
  return checked == 0 ? -1 : 0;
}

static const source_def cam_world_youtube_curated_def = {
  .id = YTC_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: curated YouTube live cameras (world)",
  .layer = "cameras", .category = "infrastructure", .type = "dataset",
  /* ~220 keyless requests a run, ~150 of them full channel pages: daily. */
  .update_interval_sec = 86400, .run = run,
  .url = "https://www.youtube.com/oembed",
  .description = "Curated YouTube live streams of city, harbour, beach and "
                 "traffic views (OSIRIS world lists), each checked against "
                 "YouTube on every run for its title, channel, embeddability "
                 "and current live broadcast. Positions are curated or "
                 "geocoded from the caption, not the operator's.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_youtube_curated_def)
