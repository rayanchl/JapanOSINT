/* collectors/sources/world_aircraft.c — WORLDWIDE live aircraft picture.
 *
 * Ported from OSIRIS src/app/api/flights/route.ts + the stale Node port
 * server/src/world/aviation/{aircraft,classify}.js (MIT, OSIRIS-LICENSE.txt in
 * docs/osiris/). The Japan-only `flight-adsb` (OpenSky bbox 24..46N 122..154E +
 * four adsb.lol circles) stays as it is; this is the rest of the planet.
 *
 * Upstreams, in OSIRIS's order:
 *   1. OpenSky /api/states/all?extended=1 — the bulk source, every state vector
 *      on earth. OAuth2 client-credentials only: anonymous access was withdrawn
 *      (measured 2026-12-09: anonymous answers 429 "Too many requests" on the
 *      first call; OSINTsaas AUDIT.md §4.3 recorded the same). Without
 *      OPENSKY_CLIENT_ID + OPENSKY_CLIENT_SECRET this run files ONE
 *      collector-status-notice (needs credential) and does not spend a request.
 *   2. When OpenSky gave nothing (no key, or it refused): the adsb.fi regional
 *      sweep — 30 circles of 250 NM (the provider's hard cap) over every major
 *      aviation corridor. adsb.fi allows ~1 request a second and soft-throttles
 *      above that with a 200 and an EMPTY list (OSIRIS pacer.js), so the host
 *      carries a 1,100 ms floor in core/hostgate.c; the gate paces, not a sleep
 *      here.
 *   The military feeds OSIRIS also merged (adsb.fi/adsb.lol /v2/mil) are already
 *   their own scheduled rows (sec-adsb-fi-mil, sec-adsb-lol-mil in
 *   vsrc_aviation_1.c) on the same `unified-flights` layer, so they are NOT read
 *   a second time here. airplanes.live /v2/mil answers 403 "Missing or invalid
 *   API key" (measured 2026-12-09) and keys are issued by arrangement only.
 *
 * Every aircraft is merged by ICAO hex (freshest position wins, identity fields
 * filled from the other reading) and classified commercial / private / jet /
 * military exactly as OSIRIS classifyFlight() does, combined with the engine's
 * ICAO-range military table (same ranges as flight_adsb.c). The class is a
 * reading of the record's own fields — `aircraft_class_basis` says which.
 *
 * Rule 1: a position-less state vector is dropped (no invented pin); a run in
 * which every upstream failed returns -1. Rule 2: every aircraft every upstream
 * returned is emitted; failed sweep circles are disclosed in-band. */
#include "source.h"
#include "lib/feedlib.h"
#include "lib/geojson.h"
#include "lib/jocore.h"
#include "third_party/cJSON.h"
#include "_credential_notice.inc"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WA_ID "world-aircraft"
#define OPENSKY_URL "https://opensky-network.org/api/states/all?extended=1"
#define OPENSKY_TOKEN_URL \
  "https://auth.opensky-network.org/auth/realms/opensky-network/protocol/openid-connect/token"
#define ADSBFI_BASE "https://opendata.adsb.fi/api/v2"

/* 30 regions covering every major aviation corridor at 250 NM (OSIRIS REGIONS). */
static const struct { double lat, lon; } WA_REGIONS[] = {
  { 39.8, -98.5 }, { 41.0, -74.0 }, { 33.0, -84.0 }, { 42.0, -88.0 },
  { 30.0, -97.0 }, { 47.0, -122.0 }, { 34.0, -118.0 }, { 45.0, -73.0 },
  { 49.0, -97.0 }, { 50.0, 15.0 }, { 51.5, -1.0 }, { 47.0, 2.0 },
  { 40.0, -4.0 }, { 42.0, 13.0 }, { 60.0, 15.0 }, { 52.0, 22.0 },
  { 39.0, 35.0 }, { 25.0, 45.0 }, { 22.0, 78.0 }, { 35.0, 105.0 },
  { 35.0, 136.0 }, { 37.0, 127.0 }, { 13.0, 100.0 }, { 1.0, 104.0 },
  { -25.0, 133.0 }, { -33.0, 151.0 }, { 0.0, 20.0 }, { -26.0, 28.0 },
  { -15.0, -60.0 }, { -23.0, -46.0 },
};
#define WA_NREG ((int)(sizeof WA_REGIONS / sizeof WA_REGIONS[0]))

/* ---- classification tables (OSIRIS classify) ----------------------------- */

static const char *const HELI_TYPES[] = {
  "R22","R44","R66","B06","B06T","B204","B205","B206","B212","B222","B230",
  "B407","B412","B427","B429","B430","B505","B525","AS32","AS35","AS50","AS55",
  "AS65","EC20","EC25","EC30","EC35","EC45","EC55","EC75","H125","H130","H135",
  "H145","H155","H160","H175","H215","H225","S55","S58","S61","S64","S70","S76",
  "S92","A109","A119","A139","A169","A189","AW09","MD52","MD60","MDHI","MD90",
  "NOTR","B47G","HUEY","GAMA","CABR","EXE", NULL };
static const char *const PRIVATE_JET_TYPES[] = {
  "G150","G200","G280","GLEX","G500","G550","G600","G650","G700","GLF2","GLF3",
  "GLF4","GLF5","GLF6","GL5T","GL7T","GV","GIV","CL30","CL35","CL60","BD70",
  "BD10","C25A","C25B","C25C","C500","C510","C525","C550","C560","C56X","C680",
  "C700","C750","E35L","E50P","E55P","E545","E550","FA50","FA7X","FA8X","F900",
  "F2TH","LJ35","LJ40","LJ45","LJ60","LJ70","LJ75","PC12","PC24","TBM7","TBM8",
  "TBM9","PRM1","SF50","EA50","VLJ", NULL };
static const char *const MILITARY_TYPES[] = {
  "C17","C5M","C130","C30J","KC10","KC46","KC35","E3CF","E3TF","E8A","B1B","B2",
  "B52","F16","F15","F18","F22","F35","A10","F117","RC135","E6B","P8A","P3",
  "MQ9","RQ4","U2","EP3","RC12","V22","CH47","UH60","AH64","AH1Z","MV22","EUFI",
  "RFAL","TORD","TYP","GR4", NULL };
static const char *const AIRLINER_TYPES[] = {
  "A319","A320","A321","A332","A333","A339","A343","A359","A388","B737","B738",
  "B739","B38M","B39M","B752","B753","B763","B764","B772","B77L","B77W","B788",
  "B789","B78X","E170","E175","E190","E195","CRJ7","CRJ9","AT43","AT72","DH8D",
  NULL };
static const char *const BIZJET_OPERATORS[] = {
  "EJA","EJM","NJE","LXJ","FJO","VJT","XOJ","JTL","WUP","GAJ","DPJ","CLY","TWY",
  NULL };
/* OSIRIS_MIL_CALLSIGN_RE ∪ the engine's flight_adsb.c prefixes; prefix + digit. */
static const char *const MIL_CALLSIGNS[] = {
  "RCH","KING","DUKE","EVAC","JAKE","REACH","CONVOY","CNV","SAM","JFR","JAPAN",
  "PAT","SHARK","NAVY","RESCUE","HKY","VADER","RAID","PACK", NULL };
static const struct { unsigned lo, hi; } MIL_RANGES[] = {
  { 0xae0000, 0xafffff }, { 0x43c000, 0x43cfff }, { 0xc00000, 0xc0ffff },
  { 0x868000, 0x86ffff }, { 0x7cf800, 0x7cffff }, { 0x3ea000, 0x3ebfff },
  { 0x3b7000, 0x3b7fff }, { 0x33ff00, 0x33ffff }, { 0x3443c0, 0x3443ff },
  { 0x484800, 0x4848ff }, { 0x71be00, 0x71beff },
};
static const char *const EMITTER_LABELS[] = {
  "No info","No ADS-B category","Light (<15500 lbs)","Small (15500-75000 lbs)",
  "Large (75000-300000 lbs)","High Vortex Large","Heavy (>300000 lbs)",
  "High Performance","Rotorcraft","Glider/Sailplane","Lighter-than-air",
  "Parachutist/Skydiver","Ultralight/Paraglider","Reserved","UAV",
  "Space/Trans-atmospheric","Emergency Vehicle","Service Vehicle",
  "Point Obstacle","Cluster Obstacle","Line Obstacle" };
#define N_EMITTER ((int)(sizeof EMITTER_LABELS / sizeof EMITTER_LABELS[0]))

static int in_set(const char *const *set, const char *s) {
  if (!s || !*s) return 0;
  for (; *set; set++) if (!strcmp(*set, s)) return 1;
  return 0;
}

static int prefix_digit(const char *const *set, const char *cs) {
  for (; *set; set++) {
    size_t n = strlen(*set);
    if (!strncmp(cs, *set, n) && isdigit((unsigned char)cs[n])) return 1;
  }
  return 0;
}

static int num(const cJSON *v, double *out) {
  if (v && cJSON_IsNumber(v) && isfinite(v->valuedouble)) { *out = v->valuedouble; return 1; }
  return 0;
}

static const char *sv(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  return (v && cJSON_IsString(v) && v->valuestring[0]) ? v->valuestring : NULL;
}

/* trim + upper into out */
static void up_trim(const char *s, char *out, size_t cap) {
  size_t o = 0;
  if (!s) { out[0] = 0; return; }
  while (*s == ' ' || *s == '\t') s++;
  for (; *s && o + 1 < cap; s++) out[o++] = (char)toupper((unsigned char)*s);
  while (o && (out[o - 1] == ' ' || out[o - 1] == '\t')) o--;
  out[o] = 0;
}

/* ---- readsb-shaped record from an OpenSky state vector -------------------- */

static cJSON *from_opensky(const cJSON *s, double now_s) {
  double lat, lon, v;
  const cJSON *hex = cJSON_GetArrayItem(s, 0);   /* exhaustive-ok: fixed state-vector tuple */
  if (!hex || !cJSON_IsString(hex) || !hex->valuestring[0]) return NULL;
  if (!num(cJSON_GetArrayItem(s, 6), &lat) || !num(cJSON_GetArrayItem(s, 5), &lon))
    return NULL;                                 /* no position fix: no pin */
  cJSON *a = cJSON_CreateObject();
  cJSON_AddStringToObject(a, "hex", hex->valuestring);
  const cJSON *cs = cJSON_GetArrayItem(s, 1);
  if (cs && cJSON_IsString(cs)) cJSON_AddStringToObject(a, "flight", cs->valuestring);
  cJSON_AddNumberToObject(a, "lat", lat);
  cJSON_AddNumberToObject(a, "lon", lon);
  const cJSON *og = cJSON_GetArrayItem(s, 8);
  if (og && cJSON_IsTrue(og)) cJSON_AddStringToObject(a, "alt_baro", "ground");
  else if (num(cJSON_GetArrayItem(s, 7), &v)) cJSON_AddNumberToObject(a, "alt_baro", v * 3.28084);
  if (num(cJSON_GetArrayItem(s, 13), &v)) cJSON_AddNumberToObject(a, "alt_geom", v * 3.28084);
  if (num(cJSON_GetArrayItem(s, 9), &v))  cJSON_AddNumberToObject(a, "gs", v * 1.94384);
  if (num(cJSON_GetArrayItem(s, 10), &v)) cJSON_AddNumberToObject(a, "track", v);
  if (num(cJSON_GetArrayItem(s, 11), &v)) cJSON_AddNumberToObject(a, "baro_rate", v * 196.85);
  const cJSON *sq = cJSON_GetArrayItem(s, 14);
  if (sq && cJSON_IsString(sq)) cJSON_AddStringToObject(a, "squawk", sq->valuestring);
  if (num(cJSON_GetArrayItem(s, 17), &v)) cJSON_AddNumberToObject(a, "category_os", v);
  const cJSON *oc = cJSON_GetArrayItem(s, 2);
  if (oc && cJSON_IsString(oc)) cJSON_AddStringToObject(a, "origin_country", oc->valuestring);
  if (num(cJSON_GetArrayItem(s, 3), &v)) cJSON_AddNumberToObject(a, "seen_pos", now_s - v > 0 ? now_s - v : 0);
  if (num(cJSON_GetArrayItem(s, 4), &v)) cJSON_AddNumberToObject(a, "last_contact", v);
  cJSON_AddStringToObject(a, "_src", "opensky");
  return a;
}

static char *opensky_token(const source_ctx *ctx, const char *cid, const char *csec) {
  char *ecid = jo_urlencode(cid), *esec = jo_urlencode(csec);
  if (!ecid || !esec) { free(ecid); free(esec); return NULL; }
  size_t n = strlen(ecid) + strlen(esec) + 80;
  char *body = malloc(n);
  if (!body) { free(ecid); free(esec); return NULL; }
  snprintf(body, n, "grant_type=client_credentials&client_id=%s&client_secret=%s", ecid, esec);
  free(ecid); free(esec);
  const char *hdrs[] = { "Content-Type: application/x-www-form-urlencoded", NULL };
  cJSON *j = feed_post_json(ctx->http, OPENSKY_TOKEN_URL, body, hdrs, 15000);
  free(body);
  if (!j) return NULL;
  const char *at = sv(j, "access_token");
  char *tok = at ? strdup(at) : NULL;
  cJSON_Delete(j);
  return tok;
}

/* -1 = refused/failed, else number of aircraft appended to `out`. */
static int read_opensky(const source_ctx *ctx, cJSON *out, char *why, size_t whycap) {
  const char *cid = jo_env("OPENSKY_CLIENT_ID");
  const char *csec = jo_env("OPENSKY_CLIENT_SECRET");
  char *tok = opensky_token(ctx, cid, csec);
  if (!tok) {
    char st[96]; feed_status_describe(feed_last_json_status(), st, sizeof st);
    snprintf(why, whycap, "OpenSky OAuth token refused (%s)", st);
    return -1;
  }
  size_t alen = strlen(tok) + 32;
  char *auth = malloc(alen);
  if (!auth) { free(tok); return -1; }
  snprintf(auth, alen, "Authorization: Bearer %s", tok);
  free(tok);
  const char *hdrs[] = { auth, "Accept: application/json", NULL };
  cJSON *data = feed_get_json_h(ctx->http, OPENSKY_URL, hdrs, 60000);
  free(auth);
  if (!data) {
    char st[96]; feed_status_describe(feed_last_json_status(), st, sizeof st);
    snprintf(why, whycap, "OpenSky states/all failed (%s)", st);
    return -1;
  }
  const cJSON *states = cJSON_GetObjectItem(data, "states");
  double now_s = 0;
  num(cJSON_GetObjectItem(data, "time"), &now_s);
  int n = 0;
  if (cJSON_IsArray(states)) {
    const cJSON *s;
    cJSON_ArrayForEach(s, states) {
      cJSON *a = from_opensky(s, now_s);
      if (a) { cJSON_AddItemToArray(out, a); n++; }
    }
  } else {
    snprintf(why, whycap, "OpenSky answered without a states array");
    cJSON_Delete(data);
    return -1;
  }
  cJSON_Delete(data);
  return n;
}

/* adsb.fi sweep. Returns circles that answered; *failed gets the rest. */
static int read_adsbfi_sweep(const source_ctx *ctx, cJSON *out, int *failed, int *empty) {
  int ok = 0;
  *failed = 0; *empty = 0;
  for (int i = 0; i < WA_NREG; i++) {
    char url[160];
    snprintf(url, sizeof url, ADSBFI_BASE "/lat/%.1f/lon/%.1f/dist/250",
             WA_REGIONS[i].lat, WA_REGIONS[i].lon);
    const char *hdrs[] = { "Accept: application/json", NULL };
    cJSON *d = feed_get_json_h(ctx->http, url, hdrs, 20000);
    if (!d) { (*failed)++; continue; }
    /* adsb.fi v2 names the list "aircraft"; readsb mirrors name it "ac". */
    const cJSON *list = cJSON_GetObjectItem(d, "aircraft");
    if (!cJSON_IsArray(list)) list = cJSON_GetObjectItem(d, "ac");
    if (!cJSON_IsArray(list)) { (*failed)++; cJSON_Delete(d); continue; }
    ok++;
    if (cJSON_GetArraySize(list) == 0) (*empty)++;
    const cJSON *a;
    cJSON_ArrayForEach(a, list) {
      cJSON *c = cJSON_Duplicate(a, 1);
      cJSON_AddStringToObject(c, "_src", "adsb.fi");
      cJSON_AddItemToArray(out, c);
    }
    cJSON_Delete(d);
  }
  return ok;
}

/* ---- merge by hex (freshest position wins) -------------------------------- */

static double seen_of(const cJSON *a) {
  double v;
  if (num(cJSON_GetObjectItem(a, "seen_pos"), &v)) return v;
  if (num(cJSON_GetObjectItem(a, "seen"), &v)) return v;
  return INFINITY;
}

static void fill_missing(cJSON *win, const cJSON *lose, const char *k) {
  if (sv(win, k) || !sv(lose, k)) return;
  cJSON_DeleteItemFromObject(win, k);
  cJSON_AddStringToObject(win, k, sv(lose, k));
}

static cJSON *merge_by_hex(cJSON *all) {
  cJSON *by = cJSON_CreateObject();
  cJSON *a = all->child;
  while (a) {
    cJSON *next = a->next;
    char hex[16];
    const char *h = sv(a, "hex");
    if (!h) { a = next; continue; }
    if (*h == '~') h++;              /* readsb marks non-ICAO (TIS-B) addresses */
    size_t i = 0;
    for (; h[i] && i < sizeof hex - 1; i++) hex[i] = (char)tolower((unsigned char)h[i]);
    hex[i] = 0;
    cJSON *prev = cJSON_GetObjectItem(by, hex);
    cJSON *cur = cJSON_DetachItemViaPointer(all, a);
    if (!prev) { cJSON_AddItemToObject(by, hex, cur); a = next; continue; }
    int cur_wins = cJSON_GetObjectItem(cur, "lat") &&
                   (!cJSON_GetObjectItem(prev, "lat") || seen_of(cur) < seen_of(prev));
    cJSON *win = cur_wins ? cur : prev, *lose = cur_wins ? prev : cur;
    fill_missing(win, lose, "t");
    fill_missing(win, lose, "r");
    fill_missing(win, lose, "desc");
    fill_missing(win, lose, "origin_country");
    char wf[16], lf[16];
    up_trim(sv(win, "flight"), wf, sizeof wf);
    up_trim(sv(lose, "flight"), lf, sizeof lf);
    if (!wf[0] && lf[0]) { cJSON_DeleteItemFromObject(win, "flight"); cJSON_AddStringToObject(win, "flight", lf); }
    double fw = 0, fl = 0;
    num(cJSON_GetObjectItem(win, "dbFlags"), &fw);
    num(cJSON_GetObjectItem(lose, "dbFlags"), &fl);
    if ((long)fw != ((long)fw | (long)fl)) {
      cJSON_DeleteItemFromObject(win, "dbFlags");
      cJSON_AddNumberToObject(win, "dbFlags", (double)((long)fw | (long)fl));
    }
    /* record every upstream that saw this aircraft */
    char srcs[96];
    snprintf(srcs, sizeof srcs, "%s", sv(win, "_src") ? sv(win, "_src") : "");
    const char *ls = sv(lose, "_src");
    if (ls && !strstr(srcs, ls) && strlen(srcs) + strlen(ls) + 2 < sizeof srcs) {
      strcat(srcs, "+"); strcat(srcs, ls);
    }
    cJSON_DeleteItemFromObject(win, "_src");
    cJSON_AddStringToObject(win, "_src", srcs);
    if (cur_wins) cJSON_ReplaceItemInObject(by, hex, cur);   /* frees prev */
    else cJSON_Delete(cur);
    a = next;
  }
  return by;
}

/* ---- classify one merged record into a Feature ---------------------------- */

static cJSON *classify(const char *hex, const cJSON *f) {
  char type[16], flight[16];
  up_trim(sv(f, "t"), type, sizeof type);
  if (!strcmp(type, "TWR") || !strcmp(type, "GND")) return NULL;  /* ground stations / vehicles */
  double lat, lon;
  if (!num(cJSON_GetObjectItem(f, "lat"), &lat) || !num(cJSON_GetObjectItem(f, "lon"), &lon))
    return NULL;
  if (fabs(lat) > 90 || fabs(lon) > 180) return NULL;
  up_trim(sv(f, "flight"), flight, sizeof flight);

  const cJSON *ab = cJSON_GetObjectItem(f, "alt_baro");
  int on_ground = ab && cJSON_IsString(ab) && !strcmp(ab->valuestring, "ground");
  double alt = 0, gs = 0, track = 0, cat = -1, dbf = 0, seen;
  int has_alt = 0, has_gs = 0, has_track = 0;
  if (on_ground) { alt = 0; has_alt = 1; }
  else if (num(ab, &alt) || num(cJSON_GetObjectItem(f, "alt_geom"), &alt)) has_alt = 1;
  if (num(cJSON_GetObjectItem(f, "gs"), &gs)) { has_gs = 1; gs = round(gs * 10) / 10; }
  if (num(cJSON_GetObjectItem(f, "track"), &track) ||
      num(cJSON_GetObjectItem(f, "true_heading"), &track)) has_track = 1;
  num(cJSON_GetObjectItem(f, "category_os"), &cat);
  num(cJSON_GetObjectItem(f, "dbFlags"), &dbf);
  const char *rcat = sv(f, "category");

  int os_mil = cat == 14, os_hp = cat == 7, os_light = cat == 2;
  int os_heavy = cat == 4 || cat == 5 || cat == 6;
  int heli = in_set(HELI_TYPES, type) || cat == 8 || (rcat && !strcmp(rcat, "A7"));

  char airline[4] = "";
  if (strlen(flight) >= 4 && isupper((unsigned char)flight[0]) &&
      isupper((unsigned char)flight[1]) && isupper((unsigned char)flight[2]) &&
      isdigit((unsigned char)flight[3])) { memcpy(airline, flight, 3); airline[3] = 0; }
  int ga_callsign = 0;
  if (!airline[0]) {
    size_t L = strlen(flight);
    ga_callsign = L >= 3 && L <= 8;
    for (size_t i = 0; i < L && ga_callsign; i++)
      if (!isupper((unsigned char)flight[i]) && !isdigit((unsigned char)flight[i])) ga_callsign = 0;
  }
  int jet_cruise = has_alt && alt > 8500 / 0.3048 && has_gs && gs > 300;

  /* ICAO-range military, trusted only where the block is military-only (US) or
   * nothing about the aircraft says airliner (OSIRIS rangeHitTrusted). */
  const char *mil_reason = NULL;
  unsigned hv = 0; int hex_ok = strlen(hex) == 6;
  for (int i = 0; hex_ok && i < 6; i++) if (!isxdigit((unsigned char)hex[i])) hex_ok = 0;
  if (hex_ok) hv = (unsigned)strtoul(hex, NULL, 16);
  int range_hit = 0;
  for (size_t i = 0; hex_ok && i < sizeof MIL_RANGES / sizeof MIL_RANGES[0]; i++)
    if (hv >= MIL_RANGES[i].lo && hv <= MIL_RANGES[i].hi) range_hit = 1;
  int us_block = hex_ok && hv >= 0xae0000 && hv <= 0xafffff;
  int airliner = airline[0] || in_set(AIRLINER_TYPES, type) || os_heavy;
  if (range_hit && (us_block || !airliner)) mil_reason = "icao_range";
  else if ((long)dbf & 1) mil_reason = "db_flag";
  else if (os_mil) mil_reason = "emitter_category";
  else if (in_set(MILITARY_TYPES, type)) mil_reason = "type_code";
  else if (prefix_digit(MIL_CALLSIGNS, flight)) mil_reason = "callsign_prefix";

  const char *cls = "commercial", *basis = "default";
  if (mil_reason) { cls = "military"; basis = mil_reason; }
  else if (in_set(AIRLINER_TYPES, type)) basis = "airliner_type";
  else if (os_heavy) basis = "emitter_category";
  else if (airline[0] && in_set(BIZJET_OPERATORS, airline)) { cls = "jet"; basis = "bizjet_operator"; }
  else if (in_set(PRIVATE_JET_TYPES, type)) { cls = "jet"; basis = "type_code"; }
  else if (os_hp) { cls = "jet"; basis = "emitter_category"; }
  else if (ga_callsign && jet_cruise) { cls = "jet"; basis = "registration_callsign_at_jet_cruise"; }
  else if (ga_callsign) { cls = "private"; basis = "registration_callsign"; }
  else if (os_light) { cls = "private"; basis = "emitter_category"; }
  else if (airline[0]) basis = "airline_designator";

  cJSON *feat = gj_point_feature(round(lon * 1e5) / 1e5, round(lat * 1e5) / 1e5);
  cJSON *p = cJSON_CreateObject();
  char idb[48];
  snprintf(idb, sizeof idb, "WORLD_ADSB_%s", hex);
  cJSON_AddStringToObject(p, "id", idb);
  cJSON_AddStringToObject(p, "icao24", hex);
  if (flight[0]) cJSON_AddStringToObject(p, "callsign", flight);
  else cJSON_AddNullToObject(p, "callsign");
  const char *reg = sv(f, "r");
  if (reg) cJSON_AddStringToObject(p, "registration", reg); else cJSON_AddNullToObject(p, "registration");
  if (type[0]) cJSON_AddStringToObject(p, "aircraft_type", type); else cJSON_AddNullToObject(p, "aircraft_type");
  if (sv(f, "desc")) cJSON_AddStringToObject(p, "aircraft_description", sv(f, "desc"));
  if (has_alt) cJSON_AddNumberToObject(p, "altitude_ft", round(alt)); else cJSON_AddNullToObject(p, "altitude_ft");
  double ag;
  if (num(cJSON_GetObjectItem(f, "alt_geom"), &ag)) cJSON_AddNumberToObject(p, "geo_altitude_ft", round(ag));
  if (has_gs) cJSON_AddNumberToObject(p, "ground_speed_knots", gs); else cJSON_AddNullToObject(p, "ground_speed_knots");
  if (has_track) {
    cJSON_AddNumberToObject(p, "heading", round(track));
    cJSON_AddNumberToObject(p, "true_track", round(track));
  } else {
    cJSON_AddNullToObject(p, "heading");     /* unknown, not north */
    cJSON_AddNullToObject(p, "true_track");
  }
  double vr;
  if (num(cJSON_GetObjectItem(f, "baro_rate"), &vr) || num(cJSON_GetObjectItem(f, "geom_rate"), &vr))
    cJSON_AddNumberToObject(p, "vertical_rate_fpm", round(vr));
  if (sv(f, "squawk")) cJSON_AddStringToObject(p, "squawk", sv(f, "squawk"));
  if (sv(f, "emergency")) cJSON_AddStringToObject(p, "emergency", sv(f, "emergency"));
  cJSON_AddBoolToObject(p, "on_ground", on_ground);
  cJSON_AddStringToObject(p, "aircraft_class", cls);
  cJSON_AddStringToObject(p, "aircraft_class_basis", basis);
  cJSON_AddStringToObject(p, "aircraft_kind", heli ? "heli" : "plane");
  cJSON_AddBoolToObject(p, "is_military", mil_reason != NULL);
  if (mil_reason) cJSON_AddStringToObject(p, "military_reason", mil_reason);
  else cJSON_AddNullToObject(p, "military_reason");
  if (airline[0]) cJSON_AddStringToObject(p, "airline_code", airline);
  if (rcat) cJSON_AddStringToObject(p, "category", rcat);
  if (cat >= 0 && cat < N_EMITTER) cJSON_AddStringToObject(p, "emitter_category", EMITTER_LABELS[(int)cat]);
  if (sv(f, "origin_country")) cJSON_AddStringToObject(p, "origin_country", sv(f, "origin_country"));
  seen = seen_of(f);
  if (isfinite(seen)) cJSON_AddNumberToObject(p, "last_seen_s", round(seen));
  double nacp;
  if (num(cJSON_GetObjectItem(f, "nac_p"), &nacp)) cJSON_AddNumberToObject(p, "nac_p", nacp);
  cJSON_AddStringToObject(p, "source", sv(f, "_src") ? sv(f, "_src") : "unknown");

  char t[96];
  if (flight[0] && type[0]) snprintf(t, sizeof t, "%s (%s)", flight, type);
  else if (flight[0])       snprintf(t, sizeof t, "%s", flight);
  else if (reg)             snprintf(t, sizeof t, "%s", reg);
  else                      snprintf(t, sizeof t, "ICAO24 %s", hex);
  cJSON_AddStringToObject(p, "title", t);
  char link[96];
  snprintf(link, sizeof link, "https://globe.adsb.fi/?icao=%s", hex);
  cJSON_AddStringToObject(p, "link", link);
  cJSON_AddItemToObject(feat, "properties", p);
  return feat;
}

/* ---- entrypoint ------------------------------------------------------------ */

static int run(const source_ctx *ctx, intel_sink *sink) {
  cJSON *all = cJSON_CreateArray();
  int os_n = -1;
  char why[200] = "";

  if (jo_env("OPENSKY_CLIENT_ID") && jo_env("OPENSKY_CLIENT_SECRET")) {
    os_n = read_opensky(ctx, all, why, sizeof why);
    if (os_n < 0) fprintf(stderr, "[" WA_ID "] %s; falling back to the adsb.fi sweep\n", why);
  } else {
    jo_needs_credential(sink, WA_ID, "OpenSky Network (worldwide state vectors)",
      (const char *const[]){ "OPENSKY_CLIENT_ID", "OPENSKY_CLIENT_SECRET", NULL },
      OPENSKY_URL,
      "free OpenSky account, API client credentials (anonymous access was "
      "withdrawn); without it the run reads the adsb.fi regional sweep only");
  }

  int sweep_ok = 0, sweep_failed = 0, sweep_empty = 0, swept = 0;
  if (os_n <= 0) {
    swept = 1;
    sweep_ok = read_adsbfi_sweep(ctx, all, &sweep_failed, &sweep_empty);
  }

  if (os_n < 0 && (!swept || sweep_ok == 0)) {
    fprintf(stderr, "[" WA_ID "] every upstream failed (OpenSky: %s; adsb.fi: %d/%d circles failed)\n",
            why[0] ? why : "no credential", sweep_failed, WA_NREG);
    cJSON_Delete(all);
    return -1;
  }

  cJSON *by = merge_by_hex(all);
  cJSON_Delete(all);
  cJSON *feats = cJSON_CreateArray();
  int counts[4] = {0};
  for (cJSON *a = by->child; a; a = a->next) {
    cJSON *ft = classify(a->string, a);
    if (!ft) continue;
    const char *c = sv(cJSON_GetObjectItem(ft, "properties"), "aircraft_class");
    counts[!strcmp(c, "commercial") ? 0 : !strcmp(c, "private") ? 1 : !strcmp(c, "jet") ? 2 : 3]++;
    cJSON_AddItemToArray(feats, ft);
  }
  cJSON_Delete(by);
  int n = geojson_emit_features(sink, WA_ID, feats);
  cJSON_Delete(feats);

  if (swept && (sweep_failed > 0 || sweep_empty > 0)) {
    char reason[256];
    snprintf(reason, sizeof reason,
      "adsb.fi regional sweep: %d of %d 250 NM circles failed and %d answered an "
      "empty list (adsb.fi soft-throttles with an empty 200), so their airspace "
      "is missing from this run", sweep_failed, WA_NREG, sweep_empty);
    cJSON *extra = cJSON_CreateObject();
    cJSON_AddNumberToObject(extra, "circles_failed", sweep_failed);
    cJSON_AddNumberToObject(extra, "circles_empty", sweep_empty);
    cJSON_AddNumberToObject(extra, "circles_total", WA_NREG);
    jo_truncation_notice_ex(sink, WA_ID, "adsbfi-sweep", n, -1, reason,
      "set OPENSKY_CLIENT_ID/OPENSKY_CLIENT_SECRET (worldwide states/all), or "
      "widen the opendata.adsb.fi gap in core/hostgate.c", extra);
  }
  fprintf(stderr, "[" WA_ID "] emitted %d (opensky %d, adsb.fi circles %d ok/%d failed/%d empty; "
          "commercial %d private %d jet %d military %d)\n", n, os_n < 0 ? 0 : os_n,
          sweep_ok, sweep_failed, sweep_empty, counts[0], counts[1], counts[2], counts[3]);
  return n >= 0 ? 0 : -1;
}

static const source_def world_aircraft_def = {
  .id = WA_ID, .collector = "transport",
  .name = "World Aircraft (OpenSky + adsb.fi)",
  .name_ja = "\xe4\xb8\x96\xe7\x95\x8c\xe3\x81\xae\xe8\x88\xaa\xe7\xa9\xba\xe6\xa9\x9f",
  .category = "transport", .type = "api",
  .url = OPENSKY_URL,
  .description = "Worldwide live aircraft: OpenSky states/all (OAuth2, OPENSKY_CLIENT_ID/"
    "SECRET) or, without it, the adsb.fi 30-circle regional sweep; merged by ICAO hex and "
    "classified commercial/private/jet/military (OSIRIS rules + ICAO military ranges).",
  .layer = "unified-flights", .free_tier = 1,
  .update_interval_sec = 300, .run = run,
};
REGISTER_SOURCE(world_aircraft_def)
