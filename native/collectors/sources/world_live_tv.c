/* collectors/sources/world_live_tv.c — live TV channels, placed at their
 * broadcaster's headquarters as Wikidata states it.
 *
 * WHAT IT REPLACES. OSIRIS's live-news panel (src/app/api/live-news, ported in
 * the stale Node clone as server/src/world/news/liveTv.js) was a list of
 * channels with coordinates typed in by hand. Nothing here is typed in:
 *
 *   channels  https://iptv-org.github.io/api/channels.json   (iptv-org database)
 *   streams   https://iptv-org.github.io/api/streams.json    (iptv-org streams)
 *   places    Wikidata: every television channel (Q2001305), television
 *             station (Q1616075) or broadcaster (Q15265344) item, subclasses
 *             included, that states an official website (P856), with
 *               - P159 headquarters location and its P625 qualifier,
 *               - the P625 of the place P159 names,
 *               - the P159 -> P625 of its owner/operator/parent (P127/P137/P749).
 *
 * iptv-org's data is public domain (The Unlicense, iptv-org/database and
 * iptv-org/api LICENSE files, read 2026-12-09); Wikidata is CC0.
 *
 * HOW A CHANNEL IS PLACED. iptv-org names no Wikidata item, so the join is the
 * one identifier both sides publish: the channel's website host (lower-cased,
 * "www." removed) against the host of the item's P856. For that host the
 * best tier any matched item offers is used, in this order:
 *     hq-coordinates   the P625 qualifier on a P159 statement (the address)
 *     hq-place         the P625 of the place P159 names (usually the city)
 *     owner-hq-place   the same, of the item's owner/operator/parent
 * and the channel is placed ONLY when that tier holds exactly one point. Two
 * or more points (a shared site such as bbc.co.uk serving several items with
 * different headquarters) is ambiguous and the channel is not drawn. A channel
 * with no website, no matching item, or a match with no headquarters is
 * stored without a point. properties.geo_precision names the tier; geo_basis
 * says it is the broadcaster's headquarters, not a transmitter or studio.
 * Every outcome is counted in one collector-coverage-notice row (in-band).
 *
 * WHAT IS STORED. One row per iptv-org channel that has at least one stream
 * in streams.json, with every channel field, every stream (url, quality,
 * labels, user_agent, referrer, feed, title), and the scalar fields the site's
 * camera player reads (stream_url = the channel's first listed stream,
 * stream_type, external_url). Streams that name no channel are stored as
 * their own rows (no point: nothing says whose they are). Channels with no
 * stream are not stored; their number is stated in-band. Measured 2026-12-09:
 * 32,070 channels, 19,045 streams (2,268 with no channel), 10,494 channels
 * with a stream; prototype join placed 2,586. */
#include "source.h"
#include "third_party/cJSON.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "_jp_osint.inc"

#define LTV_ID       "world-live-tv"
#define LTV_CHANNELS "https://iptv-org.github.io/api/channels.json"
#define LTV_STREAMS  "https://iptv-org.github.io/api/streams.json"
/* The Wikidata join (one request; 34,301 rows / 12.6 MB in 11.8 s, 2026-12-09). */
#define LTV_WDQS \
  "https://query.wikidata.org/sparql?query=SELECT%20DISTINCT%20%3Fitem%20%3Fsite%20%3Fhq%20%3Fhqc%20%3Fhqq%20%3Fownhqc%20WHERE%20%7B%0A" \
  "%20%20%7B%20%3Fitem%20wdt%3AP31/wdt%3AP279%2A%20wd%3AQ2001305%20%7D%20UNION%20%7B%20%3Fitem%20wdt%3AP31/wdt%3AP279%2A%20wd%3AQ1616075%20%7D%20UNION%20%7B%20%3Fitem%20wdt%3AP31/wdt%3AP279%2A%20wd%3AQ15265344%20%7D%0A" \
  "%20%20%3Fitem%20wdt%3AP856%20%3Fsite%20.%0A" \
  "%20%20OPTIONAL%20%7B%20%3Fitem%20p%3AP159%20%3Fst%20.%20%3Fst%20ps%3AP159%20%3Fhq%20.%20OPTIONAL%20%7B%20%3Fst%20pq%3AP625%20%3Fhqq%20%7D%20OPTIONAL%20%7B%20%3Fhq%20wdt%3AP625%20%3Fhqc%20%7D%20%7D%0A" \
  "%20%20OPTIONAL%20%7B%20%3Fitem%20wdt%3AP127%7Cwdt%3AP137%7Cwdt%3AP749%20%3Fown%20.%20%3Fown%20wdt%3AP159%20%3Fownhq%20.%20%3Fownhq%20wdt%3AP625%20%3Fownhqc%20%7D%0A" \
  "%7D&format=json"

/* ── pure helpers (tests/unit/test_world_live_tv.c) ────────────────────── */

/* Website -> join key: host, lower-cased, without "www.", port or path.
 * Returns 1 when a host was found. */
static int ltv_site_key(const char *url, char *out, size_t cap) {
  if (!url || !*url || cap < 2) return 0;
  const char *p = strstr(url, "://");
  p = p ? p + 3 : url;
  const char *at = NULL, *end = p + strcspn(p, "/?#");
  for (const char *q = p; q < end; q++) if (*q == '@') at = q;
  if (at) p = at + 1;
  const char *colon = memchr(p, ':', (size_t)(end - p));
  if (colon) end = colon;
  if (end - p > 4 && !strncasecmp(p, "www.", 4)) p += 4;
  size_t n = (size_t)(end - p);
  while (n && p[n - 1] == '.') n--;
  if (!n || n >= cap) return 0;
  for (size_t i = 0; i < n; i++) {
    char c = p[i];
    out[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
  }
  out[n] = 0;
  return 1;
}

/* "Point(lon lat)" (WKT, as WDQS returns P625) -> lon, lat. WDQS prefixes a
 * coordinate on another globe with that globe's IRI ("<…Q405> Point(…)",
 * the Moon): not an Earth position, so not a placement. */
static int ltv_wkt_point(const char *s, double *lon, double *lat) {
  if (!s || *s == '<') return 0;
  const char *p = strstr(s, "Point(");
  if (!p) return 0;
  char *e1 = NULL, *e2 = NULL;
  double a = strtod(p + 6, &e1);
  if (e1 == p + 6) return 0;
  double b = strtod(e1, &e2);
  if (e2 == e1) return 0;
  if (!(a >= -180 && a <= 180 && b >= -90 && b <= 90)) return 0;
  *lon = a; *lat = b;
  return 1;
}

/* "Q123" from "http://www.wikidata.org/entity/Q123". */
static const char *ltv_qid(const char *iri) {
  if (!iri) return NULL;
  const char *s = strrchr(iri, '/');
  return s ? s + 1 : iri;
}

enum { T_ADDR = 0, T_PLACE = 1, T_OWNER = 2, NTIER = 3 };
static const char *const TIER_NAME[NTIER] = { "hq-coordinates", "hq-place", "owner-hq-place" };

/* One Wikidata binding, reduced: the join key and the point it offers per tier. */
typedef struct {
  char key[160];
  char item[24], hq[24];
  int  has[NTIER];
  double lon[NTIER], lat[NTIER];
} ltv_wd;

static int ltv_wd_cmp(const void *a, const void *b) {
  return strcmp(((const ltv_wd *)a)->key, ((const ltv_wd *)b)->key);
}

/* What the Wikidata rows sharing one key say. */
typedef struct {
  int found;          /* any row with this key                          */
  int tier;           /* best tier with a point, -1 none                 */
  int npoints;        /* distinct points at that tier (1 = placeable)    */
  double lon, lat;
  char items[200];    /* the matched items, "Q1,Q2"                      */
  char hq[24];        /* the HQ place item of the chosen point, if known */
} ltv_place;

static int same_pt(double a, double b) { return fabs(a - b) < 1e-4; }

/* Resolve `key` against the sorted table. */
static void ltv_resolve(const ltv_wd *tab, size_t n, const char *key, ltv_place *out) {
  memset(out, 0, sizeof *out);
  out->tier = -1;
  if (!tab || !n || !key) return;
  ltv_wd probe;
  snprintf(probe.key, sizeof probe.key, "%s", key);
  const ltv_wd *hit = bsearch(&probe, tab, n, sizeof *tab, ltv_wd_cmp);
  if (!hit) return;
  while (hit > tab && !strcmp(hit[-1].key, key)) hit--;     /* first of the run */
  const ltv_wd *end = hit;
  while (end < tab + n && !strcmp(end->key, key)) end++;
  out->found = 1;
  for (const ltv_wd *r = hit; r < end; r++) {               /* items, distinct */
    int dup = 0;
    for (const ltv_wd *s = hit; s < r && !dup; s++) dup = !strcmp(s->item, r->item);
    if (dup) continue;
    size_t L = strlen(out->items);
    snprintf(out->items + L, sizeof out->items - L, "%s%s", L ? "," : "", r->item);
  }
  for (int t = 0; t < NTIER; t++) {
    double plon = 0, plat = 0;
    int np = 0;
    const char *hq = NULL;
    for (const ltv_wd *r = hit; r < end; r++) {
      if (!r->has[t]) continue;
      if (np && same_pt(plon, r->lon[t]) && same_pt(plat, r->lat[t])) continue;
      if (np) { np++; break; }                              /* a second point */
      plon = r->lon[t]; plat = r->lat[t]; np = 1;
      hq = r->hq[0] ? r->hq : NULL;
    }
    if (np) {
      out->tier = t; out->npoints = np;
      out->lon = plon; out->lat = plat;
      if (hq && t != T_OWNER) snprintf(out->hq, sizeof out->hq, "%s", hq);
      return;
    }
  }
}

/* "hls" / "mp4" / NULL (the camera player's stream_type) from a stream URL. */
static const char *ltv_stream_type(const char *url) {
  if (!url) return NULL;
  size_t n = strcspn(url, "?#");
  if (n >= 5 && !strncasecmp(url + n - 5, ".m3u8", 5)) return "hls";
  if (n >= 4 && !strncasecmp(url + n - 4, ".mp4", 4)) return "mp4";
  return NULL;
}

/* ── the run ───────────────────────────────────────────────────────────── */

typedef struct { const char *ch; int idx; } ltv_sref;
static int ltv_sref_cmp(const void *a, const void *b) {
  return strcmp(((const ltv_sref *)a)->ch, ((const ltv_sref *)b)->ch);
}

static cJSON *ltv_fetch_json(const source_ctx *ctx, const char *url, int tmo,
                             const char *what) {
  const char *hdrs[] = { "Accept: application/json", NULL };
  char *body = jo_get_t(ctx, url, hdrs, LTV_ID, tmo);
  if (!body) {
    fprintf(stderr, "[" LTV_ID "] %s: fetch failed (status %ld)\n", what, jo_last_status());
    return NULL;
  }
  cJSON *j = cJSON_Parse(body);
  free(body);
  if (!j) fprintf(stderr, "[" LTV_ID "] %s: 200 body is not JSON\n", what);
  return j;
}

/* Build the sorted Wikidata table; *n rows. NULL on a malformed answer. */
static ltv_wd *ltv_wd_table(const cJSON *root, size_t *n) {
  const cJSON *b = cJSON_GetObjectItem(cJSON_GetObjectItem(root, "results"), "bindings");
  if (!cJSON_IsArray(b)) return NULL;
  size_t cap = (size_t)cJSON_GetArraySize(b), k = 0;
  ltv_wd *t = calloc(cap ? cap : 1, sizeof *t);
  if (!t) return NULL;
  const cJSON *r;
  cJSON_ArrayForEach(r, b) {
    const char *item = jo_sv(cJSON_GetObjectItem(r, "item"), "value");
    const char *site = jo_sv(cJSON_GetObjectItem(r, "site"), "value");
    if (!item || !site || !ltv_site_key(site, t[k].key, sizeof t[k].key)) continue;
    snprintf(t[k].item, sizeof t[k].item, "%s", ltv_qid(item));
    const char *hq = jo_sv(cJSON_GetObjectItem(r, "hq"), "value");
    if (hq) snprintf(t[k].hq, sizeof t[k].hq, "%s", ltv_qid(hq));
    static const char *vars[NTIER] = { "hqq", "hqc", "ownhqc" };
    for (int i = 0; i < NTIER; i++)
      t[k].has[i] = ltv_wkt_point(jo_sv(cJSON_GetObjectItem(r, vars[i]), "value"),
                                  &t[k].lon[i], &t[k].lat[i]);
    k++;
  }
  qsort(t, k, sizeof *t, ltv_wd_cmp);
  *n = k;
  return t;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *q = (ctx->entity && *ctx->entity) ? ctx->entity : NULL;
  cJSON *streams = ltv_fetch_json(ctx, LTV_STREAMS, 90000, "streams.json");
  if (!streams) return jo_fail_rc(jo_last_status(), 0);
  if (!cJSON_IsArray(streams)) { cJSON_Delete(streams); return -1; }
  cJSON *channels = ltv_fetch_json(ctx, LTV_CHANNELS, 90000, "channels.json");
  if (!channels || !cJSON_IsArray(channels)) {
    long st = jo_last_status();
    cJSON_Delete(streams); cJSON_Delete(channels);
    return jo_fail_rc(st, 0);
  }
  /* Wikidata is the placement, not the record: without it every channel is
   * still stored, unplaced, and the coverage row says why. */
  cJSON *wd = ltv_fetch_json(ctx, LTV_WDQS, 90000, "Wikidata");
  size_t nwd = 0;
  ltv_wd *tab = wd ? ltv_wd_table(wd, &nwd) : NULL;
  int wd_failed = !tab;
  cJSON_Delete(wd);

  /* streams by channel id */
  int ns = cJSON_GetArraySize(streams);
  ltv_sref *sref = calloc((size_t)(ns ? ns : 1), sizeof *sref);
  cJSON **sarr = calloc((size_t)(ns ? ns : 1), sizeof *sarr);
  if (!sref || !sarr) { free(sref); free(sarr); free(tab); cJSON_Delete(streams); cJSON_Delete(channels); return -1; }
  int nsref = 0, i = 0, orphan_streams = 0;
  cJSON *sv;
  cJSON_ArrayForEach(sv, streams) {
    sarr[i] = sv;
    const char *ch = jo_sv(sv, "channel");
    if (ch) { sref[nsref].ch = ch; sref[nsref].idx = i; nsref++; }
    i++;
  }
  qsort(sref, (size_t)nsref, sizeof *sref, ltv_sref_cmp);

  long c_total = 0, c_streamed = 0, c_nostream = 0, emitted = 0;
  long placed[NTIER] = {0}, no_site = 0, no_match = 0, no_hq = 0, ambiguous = 0;
  cJSON *ch;
  cJSON_ArrayForEach(ch, channels) {
    c_total++;
    const char *id = jo_sv(ch, "id");
    if (!id) continue;
    ltv_sref probe = { id, 0 };
    ltv_sref *hit = nsref ? bsearch(&probe, sref, (size_t)nsref, sizeof *sref, ltv_sref_cmp) : NULL;
    if (!hit) { c_nostream++; continue; }
    while (hit > sref && !strcmp(hit[-1].ch, id)) hit--;
    c_streamed++;
    const char *name = jo_sv(ch, "name");
    if (q && !jo_stristr(id, q) && !(name && jo_stristr(name, q))) continue;

    cJSON *p = cJSON_Duplicate(ch, 1);                     /* every channel field */
    cJSON *list = cJSON_CreateArray();
    const char *first_url = NULL;
    for (ltv_sref *r = hit; r < sref + nsref && !strcmp(r->ch, id); r++) {
      cJSON_AddItemToArray(list, cJSON_Duplicate(sarr[r->idx], 1));
      if (!first_url) first_url = jo_sv(sarr[r->idx], "url");
    }
    cJSON_AddNumberToObject(p, "stream_count", cJSON_GetArraySize(list));
    cJSON_AddItemToObject(p, "streams", list);
    cJSON_AddStringToObject(p, "source", "iptv-org");
    if (first_url) {
      cJSON_AddStringToObject(p, "stream_url", first_url);
      const char *stp = ltv_stream_type(first_url);
      if (stp) cJSON_AddStringToObject(p, "stream_type", stp);
    }
    const char *web = jo_sv(ch, "website");
    if (web) cJSON_AddStringToObject(p, "external_url", web);

    char key[160];
    ltv_place pl;
    memset(&pl, 0, sizeof pl);
    pl.tier = -1;
    const char *why;
    if (!web || !ltv_site_key(web, key, sizeof key)) { no_site++; why = "no website in iptv-org: nothing to join on"; }
    else if (wd_failed) { no_match++; why = "Wikidata did not answer this run"; }
    else {
      ltv_resolve(tab, nwd, key, &pl);
      if (!pl.found) { no_match++; why = "no Wikidata channel/broadcaster item states this website"; }
      else if (pl.tier < 0) { no_hq++; why = "the matching Wikidata item(s) state no headquarters with a coordinate"; }
      else if (pl.npoints > 1) { ambiguous++; why = "the website is shared by Wikidata items with different headquarters"; }
      else { placed[pl.tier]++; why = NULL; }
      cJSON_AddStringToObject(p, "join_key", key);
      if (pl.items[0]) cJSON_AddStringToObject(p, "wikidata_items", pl.items);
    }
    int drawn = why == NULL;
    if (drawn) {
      cJSON_AddStringToObject(p, "geo_precision", TIER_NAME[pl.tier]);
      cJSON_AddStringToObject(p, "geo_basis",
        "broadcaster headquarters as Wikidata states it (P159), joined on the "
        "channel's website; not a studio or transmitter site");
      if (pl.hq[0]) cJSON_AddStringToObject(p, "hq_item", pl.hq);
    } else {
      cJSON_AddStringToObject(p, "geo_status", why);
    }
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    char link[320];
    snprintf(link, sizeof link, "https://iptv-org.github.io/?q=%s", id);
    intel_item it = {0};
    it.remote_key      = id;
    it.title           = name ? name : id;
    it.summary         = drawn ? "Live TV channel (placed at its broadcaster's HQ)"
                               : "Live TV channel (not placed)";
    it.lang            = "en";
    it.link            = web ? web : link;
    it.record_type     = "tv-channel";
    it.properties_json = pj;
    it.tags_json       = "[\"live-tv\",\"iptv-org\",\"broadcaster\"]";
    if (drawn) { it.has_geo = 1; it.lat = pl.lat; it.lon = pl.lon; }
    if (sink->emit(sink, &it) >= 0) emitted++;
    free(pj);
  }

  /* streams that name no channel: their own rows, no point */
  for (int k = 0; k < ns; k++) {
    if (jo_sv(sarr[k], "channel")) continue;
    orphan_streams++;
    const char *url = jo_sv(sarr[k], "url");
    const char *title = jo_sv(sarr[k], "title");
    if (!url) continue;
    if (q && !jo_stristr(url, q) && !(title && jo_stristr(title, q))) continue;
    cJSON *p = cJSON_Duplicate(sarr[k], 1);
    cJSON_AddStringToObject(p, "source", "iptv-org");
    cJSON_AddStringToObject(p, "stream_url", url);
    const char *stp = ltv_stream_type(url);
    if (stp) cJSON_AddStringToObject(p, "stream_type", stp);
    if (title) cJSON_AddStringToObject(p, "name", title);
    cJSON_AddStringToObject(p, "geo_status", "stream names no channel: nothing says whose it is");
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    char key[600];
    snprintf(key, sizeof key, "stream|%.580s", url);
    intel_item it = {0};
    it.remote_key = key; it.title = title ? title : url; it.lang = "en";
    it.summary = "Live TV stream (no channel in iptv-org)";
    it.link = url; it.record_type = "tv-stream"; it.properties_json = pj;
    it.tags_json = "[\"live-tv\",\"iptv-org\"]";
    if (sink->emit(sink, &it) >= 0) emitted++;
    free(pj);
  }

  /* In-band coverage: every channel accounted for. */
  if (!q) {
    cJSON *c = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "source_id", LTV_ID);
    cJSON_AddNumberToObject(c, "channels_in_channels_json", (double)c_total);
    cJSON_AddNumberToObject(c, "channels_with_stream", (double)c_streamed);
    cJSON_AddNumberToObject(c, "channels_without_stream_not_stored", (double)c_nostream);
    cJSON_AddNumberToObject(c, "streams_in_streams_json", ns);
    cJSON_AddNumberToObject(c, "streams_naming_no_channel_stored_unplaced", orphan_streams);
    cJSON *pc = cJSON_CreateObject();
    for (int t = 0; t < NTIER; t++) cJSON_AddNumberToObject(pc, TIER_NAME[t], (double)placed[t]);
    cJSON_AddItemToObject(c, "placed_by_precision", pc);
    cJSON *up = cJSON_CreateObject();
    cJSON_AddNumberToObject(up, "no_website", (double)no_site);
    cJSON_AddNumberToObject(up, wd_failed ? "wikidata_unavailable" : "no_wikidata_match", (double)no_match);
    cJSON_AddNumberToObject(up, "wikidata_item_without_hq", (double)no_hq);
    cJSON_AddNumberToObject(up, "ambiguous_headquarters", (double)ambiguous);
    cJSON_AddItemToObject(c, "listed_not_drawn", up);
    cJSON_AddNumberToObject(c, "wikidata_rows", (double)nwd);
    char *cj = cJSON_PrintUnformatted(c);
    cJSON_Delete(c);
    long drawn_n = placed[0] + placed[1] + placed[2];
    char title[200];
    snprintf(title, sizeof title, "%s placed %ld of %ld streamed channels at a broadcaster HQ",
             LTV_ID, drawn_n, c_streamed);
    intel_item note = {0};
    note.remote_key = "coverage";
    note.title = title;
    note.summary = "Channels without a resolvable headquarters are stored and listed, not drawn.";
    note.lang = "en";
    note.record_type = "collector-coverage-notice";
    note.properties_json = cj;
    note.tags_json = "[\"coverage-notice\"]";
    sink->emit(sink, &note);
    free(cj);
    if (c_nostream > 0)
      jo_trunc_notice_scoped(sink, LTV_ID, "no-stream", LTV_CHANNELS, (long)c_streamed, (long)c_total,
        "channels.json entries with no stream in streams.json are not stored: this "
        "source is the live-stream index, and a channel with nothing to play is not live TV",
        "read channels.json into a channel-registry source if the full register is wanted");
  }
  fprintf(stderr, "[" LTV_ID "] channels=%ld streamed=%ld placed=%ld/%ld/%ld "
                  "no_site=%ld no_match=%ld no_hq=%ld ambiguous=%ld orphan_streams=%d "
                  "emitted=%ld wikidata_rows=%zu%s\n",
          c_total, c_streamed, placed[0], placed[1], placed[2], no_site, no_match,
          no_hq, ambiguous, orphan_streams, emitted, nwd,
          wd_failed ? " (Wikidata failed: nothing placed)" : "");
  free(sref); free(sarr); free(tab);
  cJSON_Delete(streams); cJSON_Delete(channels);
  return 0;
}

static const source_def world_live_tv_def = {
  .id = LTV_ID, .collector = "world_outlets",
  .name = "Live TV channels (iptv-org), at the broadcaster's HQ (Wikidata)",
  .name_ja = "\xe3\x83\xa9\xe3\x82\xa4\xe3\x83\x96TV (iptv-org)",
  .update_interval_sec = 86400, .run = run,
  .category = "media", .type = "dataset", .url = LTV_CHANNELS,
  .description = "Every iptv-org channel with a live stream (every stream URL kept), "
                 "placed at its broadcaster's headquarters as Wikidata states it (P159, "
                 "joined on the channel's website); channels with no resolvable HQ are "
                 "stored unplaced and counted in a coverage row.",
  .license = "iptv-org: The Unlicense (public domain); Wikidata: CC0.",
  .free_tier = 1,
  .accepts = "text",
};
REGISTER_SOURCE(world_live_tv_def)
