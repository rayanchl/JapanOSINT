/* collectors/sources/reg_courts.c
 * Legal case-law search across four public court databases, dispatched on
 * ctx->source_id from a single run():
 *   COURT_BAILII  — British & Irish Legal Information Institute (bailii.org)
 *   COURT_CANLII  — Canadian Legal Information Institute (canlii.org)
 *   COURT_AUSTLII — Australasian Legal Information Institute (austlii.edu.au)
 *   COURT_CJEU    — EU Court of Justice case law (curia.europa.eu)
 * On-demand entity pivot: ctx->entity = a party / case name. Each source
 * fetches the real server-rendered results page and emits one intel_item per
 * result anchor via jo_emit_anchors (REAL extracted links/titles only).
 * CanLII has no server-rendered page for the #search fragment; its JSON
 * endpoint ajaxSearch.do is queried with the text in the query string instead
 * (the fragment never reaches the server, measured 2026-12-13). Keyless, all
 * free_tier=1. */
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "_jp_osint.inc"

/* CanLII's human search URL (https://www.canlii.org/en/#search/text=…) puts
 * the query after '#', a fragment the browser never sends. The site's own
 * search UI calls this JSON endpoint instead:
 *   GET https://www.canlii.org/en/search/ajaxSearch.do?type=decision&text=…&page=1
 * results[] items carry `path` (site-relative decision page) and metadata;
 * each item's whole JSON is kept as the record body. 403 (WAF) is a failure. */
static int canlii_run(const source_ctx *ctx, intel_sink *sink, const char *enc,
                      const char *q) {
  seen_set seen = {0};
  int emitted = 0, skipped = 0;
  /* Walk pages until the upstream returns nothing new (the last page repeats
   * its 25 items or returns an empty array). A failed later page is disclosed
   * in-band instead of ending the walk silently. */
  for (int page = 1; ; page++) {
    char url[1024];
    snprintf(url, sizeof url,
      "https://www.canlii.org/en/search/ajaxSearch.do?type=decision&text=%s&page=%d&sort=decisionDateDesc",
      enc, page);
    const char *hdrs[] = { "Accept: application/json", NULL };
    char *body = jo_get(ctx, url, hdrs, "COURT_CANLII");
    if (!body) {
      long st = jo_last_status();
      if (page == 1) { seen_free(&seen); return jo_fail_rc(st, 0); }
      jo_truncation_notice_ex(sink, "COURT_CANLII", q, emitted, -1,
        "a later CanLII result page was refused or failed; later results were not read",
        "re-run; the walk starts again at page 1", NULL);
      seen_free(&seen);
      return 0;
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    const cJSON *results = root ? cJSON_GetObjectItem(root, "results") : NULL;
    if (!root || !cJSON_IsArray(results)) {
      if (root) cJSON_Delete(root);
      if (page == 1) { seen_free(&seen); return -1; }
      jo_truncation_notice_ex(sink, "COURT_CANLII", q, emitted, -1,
        "a later CanLII result page was not the JSON search answer; later results were not read",
        "re-run; the walk starts again at page 1", NULL);
      seen_free(&seen);
      return 0;
    }
    int nres = cJSON_GetArraySize(results), fresh = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, results) {
      if (!cJSON_IsObject(item)) { skipped++; continue; }
      const char *path = jo_sv(item, "path");
      if (!path || !*path) { skipped++; continue; }
      char link[900];
      if (!strncmp(path, "http", 4)) snprintf(link, sizeof link, "%s", path);
      else snprintf(link, sizeof link, "https://www.canlii.org%s", path);
      if (!seen_add(&seen, link)) continue;          /* one record per decision */
      fresh++;
      const char *title = jo_sv(item, "title");
      if (!title || !*title) title = jo_sv(item, "name");
      if (!title || !*title) title = jo_sv(item, "citation");
      if (!title || !*title) title = path;
      const char *citation = jo_sv(item, "citation");
      char *bj = cJSON_PrintUnformatted(item);
      cJSON *props = cJSON_CreateObject();
      cJSON_AddStringToObject(props, "service", "COURT_CANLII");
      cJSON_AddStringToObject(props, "entity", q);
      cJSON_AddStringToObject(props, "path", path);
      cJSON_AddBoolToObject(props, "success", 1);
      char *pj = cJSON_PrintUnformatted(props);
      cJSON_Delete(props);
      intel_item it = {0};
      it.remote_key = link;
      it.title = title;
      it.body = bj;
      it.summary = citation;
      it.link = link;
      it.lang = "en";
      it.record_type = "court-case";
      it.properties_json = pj;
      it.tags_json = "[\"osint-search\",\"COURT_CANLII\"]";
      if (sink->emit(sink, &it) >= 0) emitted++;
      free(bj); free(pj);
    }
    cJSON_Delete(root);
    if (nres == 0 || fresh == 0) break;
  }
  seen_free(&seen);
  if (skipped)
    jo_truncation_notice_ex(sink, "COURT_CANLII", q, emitted, -1,
      "result item without a decision path was skipped", NULL, NULL);
  fprintf(stderr, "[court_canlii] emitted %d\n", emitted);
  return 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *q = ctx->entity;
  if (!q || !*q) return -1;
  const char *id = ctx->source_id ? ctx->source_id : "";

  char *enc = jo_urlencode(q);
  if (!enc) return -1;
  char url[1024];
  int n = 0;

  if (strcmp(id, "COURT_BAILII") == 0) {
    snprintf(url, sizeof url,
      "https://www.bailii.org/cgi-bin/lucy_search_1.cgi?query=%s", enc);
    n = jo_emit_anchors(ctx, sink, url, "/", "COURT_BAILII", "court-case",
                        "https://www.bailii.org", q, 25, "court_bailii");
  } else if (strcmp(id, "COURT_CANLII") == 0) {
    int rc = canlii_run(ctx, sink, enc, q);
    free(enc);
    return rc;
  } else if (strcmp(id, "COURT_AUSTLII") == 0) {
    snprintf(url, sizeof url,
      "http://www.austlii.edu.au/cgi-bin/sinosrch.cgi?query=%s", enc);
    n = jo_emit_anchors(ctx, sink, url, "/", "COURT_AUSTLII", "court-case",
                        "http://www.austlii.edu.au", q, 25, "court_austlii");
  } else if (strcmp(id, "COURT_CJEU") == 0) {
    snprintf(url, sizeof url,
      "https://curia.europa.eu/juris/liste.jsf?text=%s", enc);
    n = jo_emit_anchors(ctx, sink, url, "juris", "COURT_CJEU", "court-case",
                        "https://curia.europa.eu", q, 25, "court_cjeu");
  } else {
    free(enc);
    return -1;
  }
  free(enc);
  (void)n;
  return 0;   /* honest empty is not an error */
}

static const source_def court_bailii_def = {
  .id = "COURT_BAILII", .collector = "osint_" "investigation",
  .name = "BAILII Case Law Search", .name_ja = "BAILII 判例検索",
  .update_interval_sec = 0, .run = run,
  .category = "investigation", .type = "scraped",
  .url = "internal://osint/court_bailii",
  .description = "British & Irish Legal Information Institute — full-text case law search (keyless, anchor-scrape)",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(court_bailii_def)

static const source_def court_canlii_def = {
  .id = "COURT_CANLII", .collector = "osint_" "investigation",
  .name = "CanLII Case Law Search", .name_ja = "CanLII 判例検索",
  .update_interval_sec = 0, .run = run,
  .category = "investigation", .type = "scraped",
  .url = "internal://osint/court_canlii",
  .description = "Canadian Legal Information Institute — case law search (JSON ajaxSearch.do endpoint: decision path and metadata)",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(court_canlii_def)

static const source_def court_austlii_def = {
  .id = "COURT_AUSTLII", .collector = "osint_" "investigation",
  .name = "AustLII Case Law Search", .name_ja = "AustLII 判例検索",
  .update_interval_sec = 0, .run = run,
  .category = "investigation", .type = "scraped",
  .url = "internal://osint/court_austlii",
  .description = "Australasian Legal Information Institute — SINO full-text case law search (keyless, anchor-scrape)",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(court_austlii_def)

static const source_def court_cjeu_def = {
  .id = "COURT_CJEU", .collector = "osint_" "investigation",
  .name = "CJEU Curia Case Law Search", .name_ja = "EU司法裁判所 判例検索",
  .update_interval_sec = 0, .run = run,
  .category = "investigation", .type = "scraped",
  .url = "internal://osint/court_cjeu",
  .description = "Court of Justice of the EU (Curia) — case law list search (keyless, anchor-scrape)",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(court_cjeu_def)
