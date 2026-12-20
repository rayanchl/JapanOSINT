/* collectors/osint/sources/url_analyzer.c
 * OSINT service — port of OSINTsaas osint_tools/url_analyzer.c
 * (url_analyzer_scan → handle_url_analyzer). Canonical SERVICE = URL_ANALYZER
 * (dispatcher row {SERVICE_URL_ANALYZER, handle_url_analyzer, "URL_ANALYZER",
 * true}). On-demand (interval 0); ctx->entity = a URL. No key (URLScan.io
 * public search). Faithfully reproduces analyze_url(): submit_to_urlscan
 * (GET urlscan.io/api/v1/search/?q=<enc> → first result uuid),
 * get_urlscan_result (urlscan.io/api/v1/result/<uuid>/ → page.domain/status/
 * server, verdicts.overall.malicious, task.url), analyze_url_direct fallback
 * (fetch page, <title> extract, suspicious-phrase heuristics),
 * (the local calculate_url_score and its SAFE/.../HIGH_RISK bucketing were
 * removed 2026-12-12: only what URLScan states is reported). result_builder items
 * (URLScan.io / Direct Analysis / Reputation) become an "items" array in the
 * envelope; confidence 90 if URLScan succeeded else 70. Emits ONE
 * osint_service_result row like dns_records.c. */
#include "lib/jocore.h"
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>

/* The reputation fields, present ONLY when URLScan.io answered about THIS
 * URL, and only what URLScan stated (verdicts.overall.malicious). The local
 * score and its SAFE/LOW_RISK/... bucketing are gone (audit 2026-12-12,
 * owner's decision: no locally computed verdicts): +10 for a 200 and +15
 * for https is not a reputation. Pinned by tests/unit/test_url_analyzer.c. */
static void url_add_verdict(cJSON *data, int urlscan_ok, int is_mal, int has_mal) {
  if (urlscan_ok) {
    if (has_mal) cJSON_AddBoolToObject(data, "urlscan_malicious", is_mal);
    else cJSON_AddStringToObject(data, "reputation",
      "URLScan.io's scan of this URL states no overall malicious verdict");
  } else {
    cJSON_AddStringToObject(data, "reputation",
      "not checked: URLScan.io has no scan of this exact URL or did not answer; "
      "this record is the direct fetch only");
  }
}

/* Is a scanned URL the URL that was asked about? Scheme and host compare
 * without case, the rest exactly; one trailing '/' is ignored on either side.
 * urlscan's search is free text, so its first hit can be a scan of another
 * page on the host, or of another host entirely (audit 2026-12-12). */
static int url_same(const char *a, const char *b) {
  if (!a || !b) return 0;
  size_t la = strlen(a), lb = strlen(b);
  if (la && a[la - 1] == '/') la--;
  if (lb && b[lb - 1] == '/') lb--;
  if (la != lb) return 0;
  const char *sa = strstr(a, "://"), *sb = strstr(b, "://");
  size_t hostend = 0;
  if (sa && sb && sa - a == sb - b) {
    const char *pa = sa + 3;
    while ((size_t)(pa - a) < la && *pa != '/' && *pa != '?' && *pa != '#') pa++;
    hostend = (size_t)(pa - a);
  }
  if (hostend && strncasecmp(a, b, hostend) != 0) return 0;
  return strncmp(a + hostend, b + hostend, la - hostend) == 0;
}

/* The uuid of the most recent scan whose task.url or page.url IS the queried
 * URL, walking every result (the search returns newest first). 0 when no
 * scan of this URL exists: then URLScan has nothing to say about it. */
static int urlscan_pick_uuid(const cJSON *results, const char *url, char *uuid, size_t cap) {
  if (!cJSON_IsArray(results)) return 0;
  const cJSON *r;
  cJSON_ArrayForEach(r, results) {
    const cJSON *task = cJSON_GetObjectItem(r, "task");
    const cJSON *page = cJSON_GetObjectItem(r, "page");
    const cJSON *tu = task ? cJSON_GetObjectItem(task, "url") : NULL;
    const cJSON *pu = page ? cJSON_GetObjectItem(page, "url") : NULL;
    const cJSON *u = cJSON_GetObjectItem(r, "_id");
    if (!cJSON_IsString(u)) u = cJSON_GetObjectItem(r, "uuid");
    if (!cJSON_IsString(u) && task) u = cJSON_GetObjectItem(task, "uuid");
    if (!cJSON_IsString(u)) continue;
    if ((cJSON_IsString(tu) && url_same(tu->valuestring, url)) ||
        (cJSON_IsString(pu) && url_same(pu->valuestring, url))) {
      snprintf(uuid, cap, "%s", u->valuestring);
      return 1;
    }
  }
  return 0;
}

/* "^(?:https?://)?(?:www\.)?([^:/\s]+)" — extract host. */
static void extract_domain(const char *url, char *out, size_t cap) {
  const char *p = url;
  if (strncasecmp(p, "https://", 8) == 0) p += 8;
  else if (strncasecmp(p, "http://", 7) == 0) p += 7;
  if (strncasecmp(p, "www.", 4) == 0) p += 4;
  size_t w = 0;
  while (*p && *p != ':' && *p != '/' && *p != ' ' && *p != '\t' && w + 1 < cap)
    out[w++] = *p++;
  out[w] = 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *url = ctx->entity;
  if (!url || !*url) return -1;

  char proto[16];
  if (strncmp(url, "https://", 8) == 0) strcpy(proto, "https");
  else if (strncmp(url, "http://", 7) == 0) strcpy(proto, "http");
  else strcpy(proto, "unknown");

  char domain[256] = {0};
  extract_domain(url, domain, sizeof domain);

  /* --- submit_to_urlscan: search existing scans for a uuid --- */
  char enc[1024], surl[1200];
  jo_uri_encode_buf(url, enc, sizeof enc);
  snprintf(surl, sizeof surl, "https://urlscan.io/api/v1/search/?q=%s", enc);
  char uuid[128] = {0};
  {
    http_response hr = {0};
    int hc = http_request(ctx->http, "GET", surl, NULL, NULL, 0, 15000, 1, &hr);
    cJSON *j = (hc == 0 && hr.status == 200 && hr.body) ? cJSON_Parse(hr.body) : NULL;
    http_response_free(&hr);
    if (j) {
      urlscan_pick_uuid(cJSON_GetObjectItem(j, "results"), url, uuid, sizeof uuid);
      cJSON_Delete(j);
    }
  }

  int urlscan_ok = 0, http_status = 0, is_mal = 0, has_mal = 0;
  const char *phrases_seen[4] = {0};
  int nphrases = 0;
  long content_length = 0;
  char info_url[2048] = {0}, info_domain[256] = {0};
  char *server = NULL, *title = NULL;
  snprintf(info_url, sizeof info_url, "%s", url);
  snprintf(info_domain, sizeof info_domain, "%s", domain);

  /* --- get_urlscan_result --- */
  if (uuid[0]) {
    char rurl[256];
    snprintf(rurl, sizeof rurl, "https://urlscan.io/api/v1/result/%s/", uuid);
    http_response hr = {0};
    int hc = http_request(ctx->http, "GET", rurl, NULL, NULL, 0, 15000, 1, &hr);
    cJSON *j = (hc == 0 && hr.status == 200 && hr.body) ? cJSON_Parse(hr.body) : NULL;
    http_response_free(&hr);
    /* The result must be a scan of the queried URL too: a uuid picked on
     * page.url can carry a task.url that redirected elsewhere, which is
     * then what the result describes. */
    const cJSON *jt = j ? cJSON_GetObjectItem(j, "task") : NULL;
    const cJSON *jtu = jt ? cJSON_GetObjectItem(jt, "url") : NULL;
    const cJSON *jp = j ? cJSON_GetObjectItem(j, "page") : NULL;
    const cJSON *jpu = jp ? cJSON_GetObjectItem(jp, "url") : NULL;
    if (j && !((cJSON_IsString(jtu) && url_same(jtu->valuestring, url)) ||
               (cJSON_IsString(jpu) && url_same(jpu->valuestring, url)))) {
      fprintf(stderr, "[URL_ANALYZER] urlscan result is a scan of another URL; not used\n");
      cJSON_Delete(j);
      j = NULL;
    }
    if (j) {
      urlscan_ok = 1;
      const cJSON *task = cJSON_GetObjectItem(j, "task");
      const cJSON *page = cJSON_GetObjectItem(j, "page");
      const cJSON *verd = cJSON_GetObjectItem(j, "verdicts");
      if (task) {
        const cJSON *u = cJSON_GetObjectItem(task, "url");
        if (u && cJSON_IsString(u)) { strncpy(info_url, u->valuestring, sizeof info_url - 1);
                                      info_url[sizeof info_url - 1] = 0; }
      }
      if (page) {
        const cJSON *d = cJSON_GetObjectItem(page, "domain");
        const cJSON *s = cJSON_GetObjectItem(page, "status");
        const cJSON *sv = cJSON_GetObjectItem(page, "server");
        if (d && cJSON_IsString(d)) { strncpy(info_domain, d->valuestring, sizeof info_domain - 1);
                                      info_domain[sizeof info_domain - 1] = 0; }
        if (s && cJSON_IsNumber(s)) http_status = (int)s->valuedouble;
        if (sv && cJSON_IsString(sv)) server = strdup(sv->valuestring);
      }
      if (verd) {
        const cJSON *ov = cJSON_GetObjectItem(verd, "overall");
        const cJSON *ml = ov ? cJSON_GetObjectItem(ov, "malicious") : NULL;
        if (ml && cJSON_IsBool(ml)) { is_mal = cJSON_IsTrue(ml); has_mal = 1; }
      }
      cJSON_Delete(j);
    }
  }

  /* --- analyze_url_direct fallback --- */
  int direct_ok = 0;
  if (!urlscan_ok) {
    http_response hr = {0};
    /* The query's own URL: the strict ruleset, every hop re-judged (audit
     * 2026-12-07 — a URL typed into a search is a destination we did not choose). */
    int hc = http_request_strict(ctx->http, "GET", url, NULL, NULL, 0, 15000, 1, 1, &hr);
    if (hc == 0) {
      direct_ok = 1;
      http_status = (int)hr.status;
      content_length = (long)hr.body_len;
      if (hr.body) {
        char *ts = jo_strcasestr(hr.body, "<title>");
        char *te = jo_strcasestr(hr.body, "</title>");
        if (ts && te && te > ts) {
          ts += 7;
          long l = te - ts;
          if (l > 0 && l < 512) { title = malloc(l + 1); memcpy(title, ts, l); title[l] = 0; }
        }
        /* What the page contains, stated as the phrases found; not a
         * verdict (owner's decision 2026-12-12). */
        static const char *const ph[] = { "verify your account", "confirm your identity",
                                          "urgent action required", NULL };
        for (int k = 0; ph[k]; k++)
          if (jo_strcasestr(hr.body, ph[k])) phrases_seen[nphrases++] = ph[k];
      }
    }
    http_response_free(&hr);
  }

  /* Total failure: neither URLScan nor a direct fetch produced anything. A
   * failure, not an empty answer (it returned 0 before 2026-12-12). */
  if (!urlscan_ok && !direct_ok) {
    if (server) free(server);
    if (title) free(title);
    return -1;
  }

  /* Per-record body: the real fetched fields, flat. */
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "url", info_url);
  cJSON_AddStringToObject(data, "domain", info_domain);
  cJSON_AddStringToObject(data, "source", urlscan_ok ? "URLScan.io" : "Direct Analysis");
  cJSON_AddStringToObject(data, "protocol", proto);
  cJSON_AddNumberToObject(data, "http_status", http_status);
  if (server) cJSON_AddStringToObject(data, "server", server);
  if (title) cJSON_AddStringToObject(data, "title", title);
  if (!urlscan_ok)
    cJSON_AddNumberToObject(data, "content_length", (double)content_length);
  /* AUDIT 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). When
   * URLScan did not answer, the port still wrote is_malicious:false,
   * is_phishing:false, a score and a verdict ("LOW_RISK" for
   * https://example.com, "SAFE" for any https 200 with a Server header) —
   * a clean bill from no reputation source, the OSINTsaas CLEAR-without-a-
   * list defect. And is_phishing was never computed by anything: it was
   * false on every row. Now a verdict exists only when URLScan answered;
   * otherwise the record is what the direct fetch observed and says the
   * reputation was not checked. is_phishing is gone. */
  url_add_verdict(data, urlscan_ok, is_mal, has_mal);
  if (nphrases) {
    cJSON *pa = cJSON_AddArrayToObject(data, "phrases_on_page");
    for (int k = 0; k < nphrases; k++) cJSON_AddItemToArray(pa, cJSON_CreateString(phrases_seen[k]));
  }
  char *bj = cJSON_PrintUnformatted(data);

  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", "URL_ANALYZER");
  cJSON_AddStringToObject(props, "domain", info_domain);
  if (urlscan_ok && has_mal) cJSON_AddBoolToObject(props, "urlscan_malicious", is_mal);
  char *pj = cJSON_PrintUnformatted(props);

  char rk[300]; snprintf(rk, sizeof rk, "url:%s", url);
  char title2[400];
  snprintf(title2, sizeof title2, "%s — %s",
           info_domain[0] ? info_domain : url,
           !urlscan_ok ? "fetched, reputation not checked"
                       : !has_mal ? "URLScan scan, no overall verdict"
                       : is_mal ? "URLScan: malicious" : "URLScan: not flagged malicious");

  intel_item it = {0};
  it.remote_key      = rk;
  it.title           = title2;
  it.body            = bj;
  it.summary         = !urlscan_ok ? "URL fetched" : (has_mal && is_mal) ? "URLScan: malicious" : "URLScan scan";
  it.record_type     = "osint_service_result";
  it.properties_json = pj;
  it.tags_json       = "[\"osint-search\",\"URL_ANALYZER\"]";
  int rc = sink->emit(sink, &it);

  free(bj); free(pj);
  cJSON_Delete(data);
  cJSON_Delete(props);
  if (server) free(server);
  if (title) free(title);
  return rc >= 0 ? 0 : -1;
}

static const source_def url_analyzer_def = {
  .id = "URL_ANALYZER", .collector = "osint_" "cyber",
  .name = "URL Analyzer", .name_ja = "URL解析",
  .update_interval_sec = 0, .run = run,
  .category = "cyber", .type = "api",
  .url = "internal://osint/url-analyzer",
  .description = "Analyze a URL via URLScan.io and direct page heuristics.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(url_analyzer_def)
