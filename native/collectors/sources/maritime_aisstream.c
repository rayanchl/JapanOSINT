/* collectors/sources/maritime_aisstream.c — aisstream.io live AIS, worldwide.
 *
 * Ported from OSIRIS src/app/api/maritime/route.ts and the stale Node port
 * server/src/world/maritime/{aisstream,mid}.js (MIT, docs/osiris/).
 *
 * aisstream.io is a WebSocket-only API: open wss://stream.aisstream.io/v0/stream
 * and send, within 3 s, one JSON subscribe frame carrying the APIKey, bounding
 * boxes and message-type filter. lib/ws.c reads a socket for a bounded window
 * (the run-once scheduler model: no long-lived connection), so a run here is
 * "every AIS message aisstream relayed during the window", merged per MMSI.
 * Before lib/ws.c grew ws_collect_send() (2026-12-09) the AISSTREAM row could
 * not send the subscribe frame and honest-emptied every run.
 *
 *   aisstream-world  FEED. Global box, PositionReport + both Class B position
 *                    reports + ShipStaticData, for $JO_AISSTREAM_WINDOW_MS
 *                    (default 30 s). One row per MMSI heard; a ship with only
 *                    static data in the window is still emitted (no position,
 *                    no pin — never an invented one). Layer: unified-ais-ships.
 *   AISSTREAM        PIVOT (unchanged id, moved here from maritime_world.c).
 *                    aisstream filters by MMSI only (FiltersShipMMSI), so a
 *                    9-digit entity subscribes to that ship worldwide for the
 *                    window; any other entity is answered with an explicit
 *                    status notice, not an empty run that looks like "not at sea".
 *
 * Credential: AISSTREAM_KEY (the catalogue's name since the AISSTREAM row) or
 * AIS_API_KEY (OSIRIS's name). Unset → one collector-status-notice, no request.
 * The key is sent in the subscribe frame only, never logged.
 *
 * Flag: the ITU Maritime Identification Digits (first three digits of a ship
 * station MMSI) name the flag state; OSIRIS's MID table is reproduced. MMSI is
 * the radio identity and IMO the hull identity (OSINTsaas AUDIT.md: never
 * conflate them) — both are kept as separate fields. */
#include "source.h"
#include "lib/ws.h"
#include "lib/jocore.h"
#include "lib/joenv.h"
#include "third_party/cJSON.h"
#include "_credential_notice.inc"
#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AIS_WS_URL "wss://stream.aisstream.io/v0/stream"

/* ITU MID -> ISO 3166-1 alpha-2 (OSIRIS mid.js). */
static const struct { short mid; char cc[3]; } MID[] = {
  {201,"AL"},{202,"AD"},{203,"AT"},{204,"PT"},{205,"BE"},{206,"BY"},{207,"BG"},{208,"VA"},{209,"CY"},{210,"CY"},
  {211,"DE"},{212,"CY"},{213,"GE"},{214,"MD"},{215,"MT"},{216,"AM"},{218,"DE"},{219,"DK"},{220,"DK"},{224,"ES"},
  {225,"ES"},{226,"FR"},{227,"FR"},{228,"FR"},{229,"MT"},{230,"FI"},{231,"FO"},{232,"GB"},{233,"GB"},{234,"GB"},
  {235,"GB"},{236,"GI"},{237,"GR"},{238,"HR"},{239,"GR"},{240,"GR"},{241,"GR"},{242,"MA"},{243,"HU"},{244,"NL"},
  {245,"NL"},{246,"NL"},{247,"IT"},{248,"MT"},{249,"MT"},{250,"IE"},{251,"IS"},{252,"LI"},{253,"LU"},{254,"MC"},
  {255,"PT"},{256,"MT"},{257,"NO"},{258,"NO"},{259,"NO"},{261,"PL"},{262,"ME"},{263,"PT"},{264,"RO"},{265,"SE"},
  {266,"SE"},{267,"SK"},{268,"SM"},{269,"CH"},{270,"CZ"},{271,"TR"},{272,"UA"},{273,"RU"},{274,"MK"},{275,"LV"},
  {276,"EE"},{277,"LT"},{278,"SI"},{279,"RS"},
  {301,"AI"},{303,"US"},{304,"AG"},{305,"AG"},{306,"CW"},{307,"AW"},{308,"BS"},{309,"BS"},{310,"BM"},{311,"BS"},
  {312,"BZ"},{314,"BB"},{316,"CA"},{319,"KY"},{321,"CR"},{323,"CU"},{325,"DM"},{327,"DO"},{329,"GP"},{330,"GD"},
  {331,"GL"},{332,"GT"},{334,"HN"},{336,"HT"},{338,"US"},{339,"JM"},{341,"KN"},{343,"LC"},{345,"MX"},{347,"MQ"},
  {348,"MS"},{350,"NI"},{351,"PA"},{352,"PA"},{353,"PA"},{354,"PA"},{355,"PA"},{356,"PA"},{357,"PA"},{358,"PR"},
  {359,"SV"},{361,"PM"},{362,"TT"},{364,"TC"},{366,"US"},{367,"US"},{368,"US"},{369,"US"},{370,"PA"},{371,"PA"},
  {372,"PA"},{373,"PA"},{374,"PA"},{375,"VC"},{376,"VC"},{377,"VC"},{378,"VG"},{379,"VI"},
  {401,"AF"},{403,"SA"},{405,"BD"},{408,"BH"},{410,"BT"},{412,"CN"},{413,"CN"},{414,"CN"},{416,"TW"},{417,"LK"},
  {419,"IN"},{422,"IR"},{423,"AZ"},{425,"IQ"},{428,"IL"},{431,"JP"},{432,"JP"},{434,"TM"},{436,"KZ"},{437,"UZ"},
  {438,"JO"},{440,"KR"},{441,"KR"},{443,"PS"},{445,"KP"},{447,"KW"},{450,"LB"},{451,"KG"},{453,"MO"},{455,"MV"},
  {457,"MN"},{459,"NP"},{461,"OM"},{463,"PK"},{466,"QA"},{468,"SY"},{470,"AE"},{471,"AE"},{472,"TJ"},{473,"YE"},
  {475,"YE"},{477,"HK"},{478,"BA"},
  {501,"TF"},{503,"AU"},{506,"MM"},{508,"BN"},{510,"FM"},{511,"PW"},{512,"NZ"},{514,"KH"},{515,"KH"},{516,"CX"},
  {518,"CK"},{520,"FJ"},{523,"CC"},{525,"ID"},{529,"KI"},{531,"LA"},{533,"MY"},{536,"MP"},{538,"MH"},{540,"NC"},
  {542,"NU"},{544,"NR"},{546,"PF"},{548,"PH"},{553,"PG"},{555,"PN"},{557,"SB"},{559,"AS"},{561,"WS"},{563,"SG"},
  {564,"SG"},{565,"SG"},{566,"SG"},{567,"TH"},{570,"TO"},{572,"TV"},{574,"VN"},{576,"VU"},{577,"VU"},{578,"WF"},
  {601,"ZA"},{603,"AO"},{605,"DZ"},{607,"TF"},{608,"SH"},{609,"BI"},{610,"BJ"},{611,"BW"},{612,"CF"},{613,"CM"},
  {615,"CG"},{616,"KM"},{617,"CV"},{618,"TF"},{619,"CI"},{620,"KM"},{621,"DJ"},{622,"EG"},{624,"ET"},{625,"ER"},
  {626,"GA"},{627,"GH"},{629,"GM"},{630,"GW"},{631,"GQ"},{632,"GN"},{633,"BF"},{634,"KE"},{635,"TF"},{636,"LR"},
  {637,"LR"},{638,"SS"},{642,"LY"},{644,"LS"},{645,"MU"},{647,"MG"},{649,"ML"},{650,"MZ"},{654,"MR"},{655,"MW"},
  {656,"NE"},{657,"NG"},{659,"NA"},{660,"RE"},{661,"RW"},{662,"SD"},{663,"SN"},{664,"SC"},{665,"SH"},{666,"SO"},
  {667,"SL"},{668,"ST"},{669,"SZ"},{670,"TD"},{671,"TG"},{672,"TN"},{674,"TZ"},{675,"UG"},{676,"CD"},{677,"TZ"},
  {678,"ZM"},{679,"ZW"},
  {701,"AR"},{710,"BR"},{720,"BO"},{725,"CL"},{730,"CO"},{735,"EC"},{740,"FK"},{745,"GF"},{750,"GY"},{755,"PY"},
  {760,"PE"},{765,"SR"},{770,"UY"},{775,"VE"},
};

/* Flag for a ship-station MMSI (9 digits, first digit 2..7), or NULL. */
static const char *flag_for_mmsi(const char *m) {
  if (!m || strlen(m) != 9 || m[0] < '2' || m[0] > '7') return NULL;
  for (int i = 0; i < 9; i++) if (!isdigit((unsigned char)m[i])) return NULL;
  int mid = (m[0] - '0') * 100 + (m[1] - '0') * 10 + (m[2] - '0');
  for (size_t i = 0; i < sizeof MID / sizeof MID[0]; i++) if (MID[i].mid == mid) return MID[i].cc;
  return NULL;
}

/* AIS ship-type code -> coarse category (OSIRIS categoryForShipType). */
static const char *ship_category(int t) {
  if (t <= 0) return "unknown";
  if (t == 30) return "fishing";
  if (t == 31 || t == 32 || t == 52) return "tug";
  if (t == 35) return "military";
  if (t == 36 || t == 37) return "pleasure";
  if (t >= 40 && t <= 49) return "high-speed";
  if (t == 55) return "law-enforcement";
  if (t == 33 || t == 34 || t == 50 || t == 51 || t == 53 || t == 54 || t == 58) return "special";
  if (t >= 60 && t <= 69) return "passenger";
  if (t >= 70 && t <= 79) return "cargo";
  if (t >= 80 && t <= 89) return "tanker";
  return "other";
}

static const char *ais_key(void) {
  const char *k = jo_env("AISSTREAM_KEY");
  return k ? k : jo_env("AIS_API_KEY");
}

static int jnum(const cJSON *o, const char *k, double *out) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  if (v && cJSON_IsNumber(v) && isfinite(v->valuedouble)) { *out = v->valuedouble; return 1; }
  return 0;
}

/* AIS text fields are padded with '@' and spaces. Trimmed copy, or "" */
static void ais_str(const cJSON *o, const char *k, char *out, size_t cap) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  out[0] = 0;
  if (!v || !cJSON_IsString(v)) return;
  const char *s = v->valuestring;
  while (*s == ' ') s++;
  size_t n = strlen(s);
  while (n && (s[n - 1] == '@' || s[n - 1] == ' ')) n--;
  if (n >= cap) n = cap - 1;
  memcpy(out, s, n); out[n] = 0;
}

typedef struct {
  cJSON *ships;      /* object: mmsi -> merged ship */
  int msgs, unparsed, positions, statics;
} ais_ud;

static void set_str(cJSON *s, const char *k, const char *v) {
  if (!v || !*v) return;
  cJSON_DeleteItemFromObject(s, k);
  cJSON_AddStringToObject(s, k, v);
}
static void set_num(cJSON *s, const char *k, double v) {
  cJSON_DeleteItemFromObject(s, k);
  cJSON_AddNumberToObject(s, k, v);
}

static int on_msg(const char *data, size_t len, void *udp) {
  (void)len;
  ais_ud *u = udp;
  u->msgs++;
  cJSON *m = cJSON_Parse(data);
  if (!m) { u->unparsed++; return 0; }
  const cJSON *meta = cJSON_GetObjectItem(m, "MetaData");
  const cJSON *msg = cJSON_GetObjectItem(m, "Message");
  const char *mt = cJSON_GetStringValue(cJSON_GetObjectItem(m, "MessageType"));
  double mmsi_n;
  if (!meta || !jnum(meta, "MMSI", &mmsi_n)) { cJSON_Delete(m); return 0; }
  char mmsi[24];
  snprintf(mmsi, sizeof mmsi, "%.0f", mmsi_n);
  cJSON *s = cJSON_GetObjectItem(u->ships, mmsi);
  if (!s) { s = cJSON_CreateObject(); cJSON_AddItemToObject(u->ships, mmsi, s); }
  char buf[128];
  ais_str(meta, "ShipName", buf, sizeof buf); set_str(s, "name", buf);
  const char *ts = cJSON_GetStringValue(cJSON_GetObjectItem(meta, "time_utc"));

  const cJSON *pos = NULL;
  if (mt && msg) {
    if (!strcmp(mt, "PositionReport")) pos = cJSON_GetObjectItem(msg, "PositionReport");
    else if (!strcmp(mt, "StandardClassBPositionReport")) pos = cJSON_GetObjectItem(msg, "StandardClassBPositionReport");
    else if (!strcmp(mt, "ExtendedClassBPositionReport")) pos = cJSON_GetObjectItem(msg, "ExtendedClassBPositionReport");
  }
  if (pos) {
    double lat, lon, v;
    if ((jnum(pos, "Latitude", &lat) || jnum(meta, "latitude", &lat)) &&
        (jnum(pos, "Longitude", &lon) || jnum(meta, "longitude", &lon)) &&
        fabs(lat) <= 90 && fabs(lon) <= 180 && !(lat == 0 && lon == 0)) {
      u->positions++;
      set_num(s, "lat", lat); set_num(s, "lon", lon);
      if (jnum(pos, "Sog", &v) && v < 102.3) set_num(s, "sog", v);     /* 102.3 = not available */
      if (jnum(pos, "Cog", &v) && v < 360) set_num(s, "cog", v);       /* 360 = not available */
      if (jnum(pos, "TrueHeading", &v) && v < 360) set_num(s, "heading", v); /* 511 = n/a */
      if (jnum(pos, "NavigationalStatus", &v)) set_num(s, "nav_status", v);
      set_str(s, "ais_class", strcmp(mt, "PositionReport") ? "B" : "A");
      if (ts) set_str(s, "position_time", ts);
    }
  } else if (mt && msg && !strcmp(mt, "ShipStaticData")) {
    const cJSON *st = cJSON_GetObjectItem(msg, "ShipStaticData");
    if (st) {
      double v;
      u->statics++;
      ais_str(st, "Name", buf, sizeof buf);        set_str(s, "name", buf);
      ais_str(st, "Destination", buf, sizeof buf); set_str(s, "destination", buf);
      ais_str(st, "CallSign", buf, sizeof buf);    set_str(s, "callsign", buf);
      if (jnum(st, "ImoNumber", &v) && v > 0) set_num(s, "imo", v);
      if (jnum(st, "Type", &v)) set_num(s, "ship_type", v);
      if (jnum(st, "MaximumStaticDraught", &v) && v > 0) set_num(s, "draught_m", v);
      const cJSON *dim = cJSON_GetObjectItem(st, "Dimension");
      double a, b, c, d;
      if (dim && jnum(dim, "A", &a) && jnum(dim, "B", &b) && a + b > 0) set_num(s, "length_m", a + b);
      if (dim && jnum(dim, "C", &c) && jnum(dim, "D", &d) && c + d > 0) set_num(s, "beam_m", c + d);
      const cJSON *eta = cJSON_GetObjectItem(st, "Eta");
      if (eta) { cJSON_DeleteItemFromObject(s, "eta"); cJSON_AddItemToObject(s, "eta", cJSON_Duplicate(eta, 1)); }
    }
  }
  if (ts) set_str(s, "last_seen", ts);
  cJSON_Delete(m);
  return 0;
}

static int emit_ship(intel_sink *sink, const char *mmsi, const cJSON *s, int window_ms) {
  double lat = 0, lon = 0, v;
  int geo = jnum(s, "lat", &lat) && jnum(s, "lon", &lon);
  cJSON *p = cJSON_Duplicate(s, 1);
  cJSON_DeleteItemFromObject(p, "lat");
  cJSON_DeleteItemFromObject(p, "lon");
  cJSON_AddStringToObject(p, "mmsi", mmsi);
  const char *flag = flag_for_mmsi(mmsi);
  if (flag) cJSON_AddStringToObject(p, "flag", flag);
  int t = jnum(s, "ship_type", &v) ? (int)v : 0;
  cJSON_AddStringToObject(p, "category", ship_category(t));
  cJSON_AddStringToObject(p, "vessel_type", ship_category(t));
  if (!cJSON_GetObjectItem(p, "heading") && jnum(s, "cog", &v)) cJSON_AddNumberToObject(p, "heading", v);
  cJSON_AddNumberToObject(p, "stream_window_ms", window_ms);
  cJSON_AddStringToObject(p, "source", "aisstream.io");
  if (geo) {   /* the transponder's own GNSS fix, as broadcast */
    cJSON_AddStringToObject(p, "geo_precision", "exact");
    cJSON_AddStringToObject(p, "geo_provenance", "ais-position-report");
  }
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);
  const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(s, "name"));
  char title[160];
  if (name && *name) snprintf(title, sizeof title, "%s (MMSI %s)", name, mmsi);
  else snprintf(title, sizeof title, "MMSI %s", mmsi);
  intel_item it = {0};
  it.remote_key = mmsi;
  it.title = title;
  it.lang = "en";
  it.published_at = cJSON_GetStringValue(cJSON_GetObjectItem(s, "last_seen"));
  it.record_type = "vessel-position";
  it.has_geo = geo; it.lat = lat; it.lon = lon;
  it.properties_json = pj;
  it.tags_json = "[\"ais\",\"vessel\",\"aisstream\"]";
  int r = sink->emit(sink, &it);
  free(pj);
  return r >= 0;
}

/* One windowed read. `mmsi_filter` NULL = global. Returns rows emitted or -1. */
static int ais_read(const source_ctx *ctx, intel_sink *sink, const char *key,
                    const char *mmsi_filter, int window_ms) {
  (void)ctx;
  cJSON *sub = cJSON_CreateObject();
  cJSON_AddStringToObject(sub, "APIKey", key);
  cJSON *boxes = cJSON_AddArrayToObject(sub, "BoundingBoxes");
  cJSON *box = cJSON_CreateArray();
  double sw[2] = { -90, -180 }, ne[2] = { 90, 180 };
  cJSON_AddItemToArray(box, cJSON_CreateDoubleArray(sw, 2));
  cJSON_AddItemToArray(box, cJSON_CreateDoubleArray(ne, 2));
  cJSON_AddItemToArray(boxes, box);
  if (mmsi_filter) {
    cJSON *f = cJSON_AddArrayToObject(sub, "FiltersShipMMSI");
    cJSON_AddItemToArray(f, cJSON_CreateString(mmsi_filter));
  }
  const char *types[] = { "PositionReport", "StandardClassBPositionReport",
                          "ExtendedClassBPositionReport", "ShipStaticData" };
  cJSON_AddItemToObject(sub, "FilterMessageTypes", cJSON_CreateStringArray(types, 4));
  char *frame = cJSON_PrintUnformatted(sub);
  cJSON_Delete(sub);
  if (!frame) return -1;

  ais_ud u = { cJSON_CreateObject(), 0, 0, 0, 0 };
  int got = ws_collect_send(AIS_WS_URL, NULL, frame, window_ms, 0, on_msg, &u);
  free(frame);
  /* aisstream answers a bad key with one {"error": ...} frame and a close. */
  if (got < 0 || (u.msgs == 0 && ws_last_oversize_dropped() == 0 && !mmsi_filter)) {
    fprintf(stderr, "[aisstream] %s (window %d ms)\n",
            got < 0 ? "websocket could not be opened or the subscribe frame was refused"
                    : "stream opened but delivered no message at all", window_ms);
    cJSON_Delete(u.ships);
    return -1;
  }
  int n = 0;
  for (cJSON *s = u.ships->child; s; s = s->next) n += emit_ship(sink, s->string, s, window_ms);
  if (u.unparsed > 0 || ws_last_oversize_dropped() > 0) {
    char reason[200];
    snprintf(reason, sizeof reason,
      "%d of %d stream messages were not JSON and %d exceeded the WebSocket message "
      "ceiling; they were received but could not be read",
      u.unparsed, u.msgs, ws_last_oversize_dropped());
    jo_truncation_notice_ex(sink, ctx->source_id ? ctx->source_id : "aisstream-world",
      mmsi_filter, n, -1, reason, "inspect the raw frames; raise $JO_WS_MAX_MSG_BYTES", NULL);
  }
  fprintf(stderr, "[aisstream] window %d ms: %d messages (%d positions, %d static), %d ships emitted\n",
          window_ms, u.msgs, u.positions, u.statics, n);
  cJSON_Delete(u.ships);
  return n;
}

static int run_world(const source_ctx *ctx, intel_sink *sink) {
  const char *key = ais_key();
  if (!key)
    return jo_needs_credential(sink, "aisstream-world", "aisstream.io",
      (const char *const[]){ "AISSTREAM_KEY", "AIS_API_KEY", NULL }, AIS_WS_URL,
      "free key at aisstream.io (GitHub sign-in); either variable name works");
  int window = jo_env_int_strict("JO_AISSTREAM_WINDOW_MS", 30000, 1000, INT_MAX);
  return ais_read(ctx, sink, key, NULL, window) < 0 ? -1 : 0;
}

static int run_pivot(const source_ctx *ctx, intel_sink *sink) {
  const char *q = ctx->entity;
  if (!q || !*q) return -1;
  const char *key = ais_key();
  if (!key)
    return jo_needs_credential(sink, ctx->source_id ? ctx->source_id : "AISSTREAM", "aisstream.io",
      (const char *const[]){ "AISSTREAM_KEY", "AIS_API_KEY", NULL }, AIS_WS_URL,
      "free key at aisstream.io (GitHub sign-in)");
  int is_mmsi = strlen(q) == 9;
  for (int i = 0; is_mmsi && i < 9; i++) if (!isdigit((unsigned char)q[i])) is_mmsi = 0;
  if (!is_mmsi) {
    /* Not an empty answer: the question cannot be put to this upstream. */
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "status", "unsupported_entity");
    cJSON_AddStringToObject(p, "query", q);
    cJSON_AddStringToObject(p, "accepts", "mmsi (9 digits)");
    cJSON_AddBoolToObject(p, "request_spent", 0);
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    intel_item note = {0};
    note.remote_key = "collector-unsupported-entity";
    note.title = "aisstream.io — only an MMSI can be asked";
    note.summary = "aisstream.io filters a live subscription by MMSI only (9 digits); a "
      "ship name or IMO number cannot be asked, so no request was made. Resolve the "
      "MMSI first (the AIS layer or a registry) and ask again.";
    note.lang = "en";
    note.record_type = "collector-status-notice";
    note.sub_source_id = ctx->source_id ? ctx->source_id : "AISSTREAM";
    note.properties_json = pj ? pj : "{}";
    note.tags_json = "[\"collector-status\",\"unsupported-entity\"]";
    sink->emit(sink, &note);
    free(pj);
    return 0;
  }
  int window = jo_env_int_strict("JO_AISSTREAM_PIVOT_WINDOW_MS", 60000, 1000, INT_MAX);
  return ais_read(ctx, sink, key, q, window) < 0 ? -1 : 0;
}

static const source_def aisstream_world_def = {
  .id = "aisstream-world", .collector = "transport",
  .name = "aisstream.io Live AIS (worldwide)",
  .name_ja = "aisstream.io ライブAIS（全世界）",
  .category = "transport", .type = "api",
  .url = AIS_WS_URL,
  .description = "aisstream.io worldwide AIS WebSocket read for a bounded window per run "
    "(position reports class A/B + static data), merged per MMSI with flag from the ITU MID. "
    "Needs AISSTREAM_KEY (or AIS_API_KEY).",
  .layer = "unified-ais-ships", .free_tier = 0,
  .update_interval_sec = 600, .run = run_world,
};
REGISTER_SOURCE(aisstream_world_def)

static const source_def aisstream_def = {
  .id = "AISSTREAM", .collector = "osint_" "transport",
  .name = "aisstream.io Live AIS", .name_ja = "aisstream.io ライブAIS",
  .update_interval_sec = 0, .run = run_pivot,
  .category = "transport", .type = "api",
  .url = "https://aisstream.io",
  .description = "aisstream.io — one ship's live AIS by MMSI (WebSocket subscription "
    "filtered to that MMSI for a bounded window; needs AISSTREAM_KEY or AIS_API_KEY)",
  /* an MMSI is a vessel's number; "mmsi" named no type and was ignored */
  .layer = NULL, .free_tier = 1, .accepts = "vessel",
};
REGISTER_SOURCE(aisstream_def)
