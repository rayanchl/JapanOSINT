/* collectors/osint/sources/dark_web_monitor.c
 * OSINT service — faithful port of OSINTsaas osint_tools/dark_web_monitor.c
 * (dark_web_search → handle_dark_web_monitor). Canonical SERVICE id in
 * osint_dispatcher.c: {SERVICE_DARK_WEB_MONITOR, handle_dark_web_monitor,
 * "DARK_WEB_MONITOR", true}. (DEEP_WEB_SEARCH alias → handle_deep_web_search,
 * a different handler → not this file.) Entity = search term or .onion URL.
 * INTELX_API_KEY is optional (its absence just omits the intelx sub-object;
 * ahmia.fi + pastebin are keyless), so NOT a hard gate. Reproduces upstream
 * `root` exactly: onion-URL branch → {query,query_type:"onion_url",
 * valid_onion_format,tor2web_url,disclaimer}; term branch →
 * {query,search_timestamp,query_type:"search_term", <monitor fields merged:
 * target,monitor_type,tor_search,paste_search,intelx?,total_mentions,
 * risk_score,risk_level>, disclaimer}. success=true conf 70. Emits one
 * osint_service_result row (body = {success,confidence,data}). */
#include "_partial_failure.inc"   /* a refused leg is not "no mentions" */
#include "lib/jocore.h"
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

/* Extract unique <addr>.onion strings from text. */
static cJSON *extract_onions(const char *text) {
  cJSON *a = cJSON_CreateArray();
  if (!text) return a;
  const char *p = text;
  while ((p = strstr(p, ".onion")) != NULL) {
    const char *e = p;
    const char *s = p;
    while (s > text) {
      char c = tolower((unsigned char)s[-1]);
      if ((c >= 'a' && c <= 'z') || (c >= '2' && c <= '7')) s--;
      else break;
    }
    size_t alen = (size_t)(e - s);
    if (alen >= 16) {
      size_t tot = alen + 6;
      char *o = malloc(tot + 1);
      memcpy(o, s, tot); o[tot] = 0;
      int dup = 0, n = cJSON_GetArraySize(a);
      for (int i = 0; i < n; i++) {
        cJSON *it = cJSON_GetArrayItem(a, i);
        if (it && cJSON_IsString(it) && strcmp(it->valuestring, o) == 0) { dup = 1; break; }
      }
      if (!dup) cJSON_AddItemToArray(a, cJSON_CreateString(o));
      free(o);
    }
    p = e + 6;
  }
  return a;
}

/* Ahmia's OWN onion service. It is in the header/footer of every page Ahmia
 * serves — results, the empty-result page and the homepage alike. */
static const char *const AHMIA_SELF[] = {
  "juhanurmihxlp77nkq76byazcldy2hlmovfu2epvl5ankdibsot4csyd.onion",
  "msydqstlz2kzerdg.onion",                      /* its retired v2 address */
  NULL
};

/* The onions a page of Ahmia RESULTS names, or NULL when the page is not a
 * result page (*reached = 0).
 *
 * AUDIT 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). The port took
 * every ".onion" string anywhere on the page. Ahmia now redirects
 * /search/?q= to its homepage unless a per-session form token is sent, and the
 * homepage carries exactly one onion: Ahmia's own. So every query — an email,
 * a company, a word — stored one "dark web mention" of the search engine
 * itself (measured 2026-12-07 for "example.com"). OSINTsaas found the same
 * thing in the original and fixed it there (its AUDIT.md §0g.3: "the onion
 * site mentioning the target was the search engine's own address"). Now only
 * a page with result entries counts as an answer, and Ahmia's own address is
 * never a result. Pinned by tests/unit/test_dark_web_monitor.c. */
static cJSON *ahmia_onions_from_page(const char *body, int *reached) {
  *reached = 0;
  if (!body) return NULL;
  const char *res = strstr(body, "class=\"result");
  if (!res) {
    /* Not a result page. Ahmia's own "no results" page says so in words; a
     * page that does neither (the homepage, a challenge) was not an answer. */
    if (jo_strcasestr((char *)body, "No results found") ||
        jo_strcasestr((char *)body, "Sorry, but Ahmia couldn't find")) {
      *reached = 1;
      return cJSON_CreateArray();
    }
    return NULL;
  }
  *reached = 1;
  cJSON *all = extract_onions(res);
  cJSON *out = cJSON_CreateArray();
  const cJSON *o;
  cJSON_ArrayForEach(o, all) {
    int self = 0;
    for (int i = 0; AHMIA_SELF[i]; i++)
      if (cJSON_IsString(o) && jo_strcasestr(o->valuestring, AHMIA_SELF[i])) self = 1;
    if (!self && cJSON_IsString(o)) cJSON_AddItemToArray(out, cJSON_CreateString(o->valuestring));
  }
  cJSON_Delete(all);
  return out;
}

/* search_ahmia: onion-search scrape → array of discovered .onion URLs, or NULL
 * when Ahmia did not answer with a result page. Caller owns it. */
static cJSON *search_ahmia(http_client *h, const char *q) {
  char enc[1024]; jo_uri_encode_buf(q, enc, sizeof enc);
  char url[1100];
  snprintf(url, sizeof url, "https://ahmia.fi/search/?q=%s", enc);
  http_response hr = {0};
  int hc = http_request(h, "GET", url, NULL, NULL, 0, 20000, 1, &hr);
  if (hc != 0 || hr.status != 200 || !hr.body) {
    http_response_free(&hr);
    return NULL;
  }
  int reached = 0;
  cJSON *on = ahmia_onions_from_page(hr.body, &reached);
  http_response_free(&hr);
  if (!reached) fprintf(stderr, "[DARK_WEB_MONITOR] ahmia answered a page with no "
                                "result list (homepage/token wall) — not searched\n");
  return on;
}

/* search_pastebin: real Pastebin search → the DISTINCT paste URLs the result
 * page links to. Each hit in the fetched HTML is a `/raw/<key>` reference; we
 * surface every one of them (exhaustive use — the earlier version counted the
 * `/raw/` occurrences and discarded the paste identities behind them). Returns
 * a (possibly empty) array of "https://pastebin.com/<key>" strings; caller owns
 * it. */
static cJSON *search_pastebin(http_client *h, const char *q, int *reached) {
  cJSON *a = cJSON_CreateArray();
  char enc[1024]; jo_uri_encode_buf(q, enc, sizeof enc);
  char url[1100];
  snprintf(url, sizeof url, "https://pastebin.com/search?q=%s", enc);
  http_response hr = {0};
  int hc = http_request(h, "GET", url, NULL, NULL, 0, 15000, 1, &hr);
  *reached = (hc == 0 && hr.status == 200 && hr.body);
  if (*reached) {
    const char *p = hr.body;
    while ((p = strstr(p, "/raw/")) != NULL) {
      const char *k = p + 5;                 /* start of the paste key */
      size_t klen = 0;
      while (k[klen] && ((k[klen] >= 'a' && k[klen] <= 'z') ||
                         (k[klen] >= 'A' && k[klen] <= 'Z') ||
                         (k[klen] >= '0' && k[klen] <= '9')) && klen < 16)
        klen++;
      if (klen >= 6) {                        /* pastebin keys are ~8 chars */
        char purl[64];
        snprintf(purl, sizeof purl, "https://pastebin.com/%.*s", (int)klen, k);
        int dup = 0, n = cJSON_GetArraySize(a);
        for (int i = 0; i < n; i++) {
          cJSON *it = cJSON_GetArrayItem(a, i);
          if (it && cJSON_IsString(it) && strcmp(it->valuestring, purl) == 0) { dup = 1; break; }
        }
        if (!dup) cJSON_AddItemToArray(a, cJSON_CreateString(purl));
      }
      p = k + (klen ? klen : 1);
    }
  }
  http_response_free(&hr);
  return a;
}

/* IntelX: start a search, then read its results. The port stopped after the
 * first call and stored the search id as a record — {"status":"pending",
 * "note":"IntelX search initiated. Use search_id to retrieve results."} — the
 * same sentence for every query, presented as a dark-web finding (audit
 * 2026-12-07). The key now travels in the x-key header (it was in the URL,
 * where a transport error printed it), and the result records are what is
 * returned: an array of IntelX result objects, NULL when IntelX did not
 * answer, and NULL without INTELX_API_KEY (*gated = 1). */
/* This run's fetch outcomes (run() owns it; one run per thread). */
static __thread jo_failset *g_fs;

static cJSON *search_intelx(http_client *h, const char *q, int *gated) {
  *gated = 0;
  const char *key = jo_getenv("INTELX_API_KEY");
  if (!key || !*key) { *gated = 1; return NULL; }
  char xkey[200]; snprintf(xkey, sizeof xkey, "x-key: %s", key);
  cJSON *req = cJSON_CreateObject();
  cJSON_AddStringToObject(req, "term", q);
  cJSON_AddNumberToObject(req, "maxresults", 100);
  cJSON_AddNumberToObject(req, "media", 0);
  cJSON_AddNumberToObject(req, "timeout", 20);
  char *body = cJSON_PrintUnformatted(req);
  cJSON_Delete(req);
  const char *hdr[3] = { "Content-Type: application/json", xkey, NULL };
  http_response hr = {0};
  int hc = http_request(h, "POST", "https://2.intelx.io/intelligent/search", hdr,
                        body, strlen(body), 20000, 1, &hr);
  free(body);
  if (hc != 0 || hr.status != 200 || !hr.body) { http_response_free(&hr); return NULL; }
  cJSON *j = cJSON_Parse(hr.body);
  http_response_free(&hr);
  const char *id = j ? jo_sv(j, "id") : NULL;
  if (!id) { cJSON_Delete(j); return NULL; }
  char url[256];
  snprintf(url, sizeof url, "https://2.intelx.io/intelligent/search/result?id=%s&limit=100", id);
  cJSON_Delete(j);
  const char *rh[2] = { xkey, NULL };
  cJSON *out = cJSON_CreateArray();
  /* status 0 = results (more may follow), 1 = done, 2 = unknown id,
   * 3 = none yet. A few short polls; what was read is what is returned. */
  for (int tries = 0; tries < 6; tries++) {
    http_response rr = {0};
    if (http_request(h, "GET", url, rh, NULL, 0, 20000, 1, &rr) != 0 ||
        rr.status != 200 || !rr.body) {
      /* results already read stay; the refused poll is said in-band */
      jo_failset_note(g_fs, url, 0, rr.status > 0 ? rr.status : -1,
                      "an IntelX result poll failed; later results not read");
      http_response_free(&rr); break;
    }
    cJSON *r = cJSON_Parse(rr.body);
    http_response_free(&rr);
    if (!r) {
      jo_failset_note(g_fs, url, 0, 200, "an IntelX result poll was not JSON");
      break;
    }
    const cJSON *recs = cJSON_GetObjectItem(r, "records"), *x;
    cJSON_ArrayForEach(x, recs) cJSON_AddItemToArray(out, cJSON_Duplicate(x, 1));
    const cJSON *st = cJSON_GetObjectItem(r, "status");
    int stv = cJSON_IsNumber(st) ? st->valueint : 1;
    cJSON_Delete(r);
    if (stv == 1 || stv == 2) break;
    if (stv == 3) sleep(2);
  }
  return out;
}

/* Emit one item. data is owned by this fn (duplicated into envelope). */
static int emit_item(intel_sink *sink, const char *q, const char *rk,
                     const char *title, const char *summary, cJSON *data) {
  /* `confidence: 70` was a constant on every row this collector has ever
   * emitted — an Ahmia hit, a Pastebin key and an IntelX search id all scored
   * 70. Nothing measured it and nothing distinguishes the three, so on a
   * 0..100 scale it reads as a calibrated likelihood that this hit really
   * concerns the searched entity, which is precisely the thing we did not
   * establish. Emit the absence instead. `success` stays: each caller only
   * reaches here with a real scraped/parsed result in hand. */
  cJSON *env = cJSON_CreateObject();
  cJSON_AddBoolToObject(env, "success", 1);
  cJSON_AddItemToObject(env, "confidence", cJSON_CreateNull());
  cJSON_AddStringToObject(env, "confidence_basis",
    "not scored: this is a keyword hit on a public index, with no relevance "
    "or attribution score from the upstream");
  cJSON_AddItemToObject(env, "data", data);   /* takes ownership */
  char *bj = cJSON_PrintUnformatted(env);

  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", "DARK_WEB_MONITOR");
  cJSON_AddStringToObject(props, "entity", q);
  cJSON_AddBoolToObject(props, "success", 1);  /* a real hit was parsed */
  cJSON_AddItemToObject(props, "confidence", cJSON_CreateNull());
  jo_props_absorb(props, bj); char *pj = cJSON_PrintUnformatted(props);
  cJSON_Delete(props);

  intel_item it = {0};
  it.remote_key      = rk;
  it.title           = title;
  it.body = bj;
  it.summary         = summary;
  it.record_type     = "osint_service_result";
  it.properties_json = pj;
  it.tags_json       = "[\"osint-search\",\"DARK_WEB_MONITOR\"]";
  int rc = sink->emit(sink, &it);

  free(bj); free(pj);
  cJSON_Delete(env);
  return rc >= 0 ? 1 : 0;
}

/* PER-RECORD EMIT: one item per discovered .onion URL (real Ahmia scrape),
 * one item per distinct Pastebin paste the search links to (real /raw/ keys),
 * and one item if IntelX (key-gated) returns a real search id. Nothing found →
 * emit nothing, return 0. */
static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *q = ctx->entity;
  if (!q || !*q) return 0;

  int emitted = 0;
  jo_failset fs;
  jo_failset_init(&fs);
  g_fs = &fs;

  int reached = 0;
  /* One item per discovered .onion URL. */
  cJSON *onions = search_ahmia(ctx->http, q);
  jo_failset_note(&fs, "https://ahmia.fi/search/", onions != NULL, -1,
                  onions ? NULL : "Ahmia was not searched (refused, or no result list)");
  if (onions) reached++;
  else onions = cJSON_CreateArray();
  int on_n = cJSON_GetArraySize(onions);
  for (int i = 0; i < on_n; i++) {
    cJSON *o = cJSON_GetArrayItem(onions, i);
    if (!o || !cJSON_IsString(o)) continue;
    const char *ourl = o->valuestring;
    cJSON *data = cJSON_CreateObject();
    cJSON_AddStringToObject(data, "onion_url", ourl);
    cJSON_AddStringToObject(data, "source", "Ahmia.fi");
    cJSON_AddStringToObject(data, "query", q);
    char rk[600]; snprintf(rk, sizeof rk, "onion:%s", ourl);
    char title[640]; snprintf(title, sizeof title, ".onion — %s", ourl);
    emitted += emit_item(sink, q, rk, title, "dark web onion result", data);
  }
  cJSON_Delete(onions);

  /* One item per distinct paste the Pastebin search links to — every paste
   * identity behind the /raw/ hits is surfaced, not just an aggregate count. */
  int pb_reached = 0;
  cJSON *pastes = search_pastebin(ctx->http, q, &pb_reached);
  if (pb_reached) reached++;
  jo_failset_note(&fs, "https://pastebin.com/", pb_reached, -1,
                  pb_reached ? NULL : "the Pastebin search was not reached");
  int paste_n = cJSON_GetArraySize(pastes);
  for (int i = 0; i < paste_n; i++) {
    cJSON *pu = cJSON_GetArrayItem(pastes, i);
    if (!pu || !cJSON_IsString(pu)) continue;
    const char *purl = pu->valuestring;
    cJSON *data = cJSON_CreateObject();
    cJSON_AddStringToObject(data, "source", "Pastebin");
    cJSON_AddStringToObject(data, "query", q);
    cJSON_AddStringToObject(data, "paste_url", purl);
    char rk[320]; snprintf(rk, sizeof rk, "paste:%s", purl);
    char title[360]; snprintf(title, sizeof title, "Pastebin paste — %s", purl);
    emitted += emit_item(sink, q, rk, title, "pastebin paste", data);
  }
  cJSON_Delete(pastes);

  /* IntelX only when INTELX_API_KEY is set: one record per result. */
  int ix_gated = 0;
  cJSON *ix = search_intelx(ctx->http, q, &ix_gated);
  if (!ix_gated)
    jo_failset_note(&fs, "https://2.intelx.io/intelligent/search", ix != NULL, -1,
                    ix ? NULL : "IntelX refused the search");
  if (ix) {
    reached++;
    const cJSON *r;
    cJSON_ArrayForEach(r, ix) {
      const char *sysid = jo_sv(r, "systemid");
      const char *name = jo_sv(r, "name");
      if (!sysid) continue;
      cJSON *data = cJSON_Duplicate(r, 1);
      cJSON_AddStringToObject(data, "source", "IntelX");
      cJSON_AddStringToObject(data, "query", q);
      char rk[320]; snprintf(rk, sizeof rk, "intelx:%s", sysid);
      char title[360]; snprintf(title, sizeof title, "IntelX — %s", name ? name : sysid);
      emitted += emit_item(sink, q, rk, title, "intelx result", data);
    }
    cJSON_Delete(ix);
  }

  /* Nothing answered and nothing emitted: the dark web was not searched,
   * which must not read as "no mentions" (rule 1). */
  g_fs = NULL;
  if (!reached && emitted == 0) { jo_failset_flush(&fs, NULL, NULL, NULL, 0); return -1; }
  /* An answer with no hits is an honest empty only when every leg answered:
   * a refused leg beside empty ones is a failure (-1), and beside hits it is
   * named in-band. */
  int rc = jo_failset_rc(&fs, emitted);
  jo_failset_flush(&fs, sink, ctx->source_id, "legs", emitted);
  return rc;
}

static const source_def dark_web_monitor_def = {
  .id = "DARK_WEB_MONITOR", .collector = "osint_" "cyber",
  .name = "Dark Web Monitor", .name_ja = "ダークウェブ監視",
  .update_interval_sec = 0, .run = run,
  .category = "cyber", .type = "api",
  .url = "internal://osint/dark-web-monitor",
  .description = "Searches Ahmia, paste sites and IntelX for dark web mentions",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(dark_web_monitor_def)
