/* collectors/osint/sources/gov_money.c
 * OSINT services — flows of public money & political finance.
 *   • jGrants        — LIVE public API: subsidy programs (keyword pivot).
 *   • Political funds — 総務省 政治資金収支報告書 index (anchor scrape).
 *   • Asset disclosures — 国会議員 資産公開 (viewing-procedure feed).
 *   • GEPS / 調達ポータル — central-gov procurement (anchor scrape).
 *   • Local tenders   — 入札情報 portals (anchor scrape).
 *   • Customs trade   — 税関 貿易統計 index (anchor scrape).
 * Real fetch or honest empty. */
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include "lib/csv.h"
#include "lib/pagewalk.h"   /* pw_resolve_url: one URL resolver */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "_jp_osint.inc"

/* ---- jGrants subsidy programs (LIVE public API) -------------------------- */
static int run_jgrants(const source_ctx *ctx, intel_sink *sink) {
  const char *kw = (ctx->entity && *ctx->entity) ? ctx->entity : "補助金";
  char *q = jo_urlencode(kw); if (!q) return 0;
  char url[640];
  snprintf(url, sizeof url,
    "https://api.jgrants-portal.go.jp/exp/v1/public/subsidies?keyword=%s&sort=created_date&order=DESC&acceptance=0", q);
  free(q);
  const char *hdrs[] = { "Accept: application/json", NULL };
  char *body = jo_get(ctx, url, hdrs, "jgrants");
  if (!body) return jo_fail_rc(jo_last_status(), 0);
  cJSON *root = cJSON_Parse(body); free(body);
  if (!root) return -1;
  int emitted = 0;
  cJSON *res = cJSON_GetObjectItem(root, "result");
  cJSON *row = NULL;
  cJSON_ArrayForEach(row, res) {
    const char *id = jo_sv(row, "id");
    const char *title = jo_sv(row, "title");
    if (!title) continue;
    const char *tgt = jo_sv(row, "target_area_search");
    const char *end = jo_sv(row, "acceptance_end_datetime");
    char link[256] = {0};
    if (id) snprintf(link, sizeof link, "https://www.jgrants-portal.go.jp/subsidy/%s", id);
    cJSON *props = cJSON_CreateObject();
    cJSON_AddStringToObject(props, "service", "jGrants");
    if (id) cJSON_AddStringToObject(props, "subsidy_id", id);
    if (tgt) cJSON_AddStringToObject(props, "target_area", tgt);
    cJSON_AddBoolToObject(props, "success", 1);
    char *pj = cJSON_PrintUnformatted(props); cJSON_Delete(props);
    intel_item it = {0};
    it.remote_key = id ? id : title; it.title = title; it.summary = tgt;
    it.link = link[0] ? link : NULL; it.published_at = end; it.lang = "ja";
    it.record_type = "subsidy-program"; it.properties_json = pj;
    it.tags_json = "[\"osint-search\",\"gov-money\"]";
    if (sink->emit(sink, &it) >= 0) emitted++;
    free(pj);
  }
  cJSON_Delete(root);
  fprintf(stderr, "[jgrants] emitted %d\n", emitted);
  return 0;
}

/* ---- charset-safe anchor scrape ------------------------------------------
 * Several of the ministry portals below serve legacy Shift_JIS and send no
 * charset in the Content-Type header. The shared jo_get()/jo_emit_anchors()
 * pair has no transcoding step, so those bytes went into TEXT columns as-is
 * and every row came back "Could not decode to UTF-8" — observed live on
 * CUSTOMS_TRADE (customs.go.jp) and POLITICAL_FUNDS (soumu.go.jp). That
 * corrupts FTS and breaks any client reading the table.
 *
 * jo_emit_anchors() is included by 134 collectors, so it is not patched here;
 * this file gets a local, charset-sniffing replacement instead. See
 * report_a7.md — the shared helper needs the same treatment centrally. */

/* Strict UTF-8 validation: 1 if every sequence is well-formed. */
static int gm_is_utf8(const unsigned char *s, size_t n) {
  for (size_t i = 0; i < n; ) {
    unsigned char c = s[i];
    int extra;
    if (c < 0x80) { i++; continue; }
    else if ((c & 0xE0) == 0xC0) { extra = 1; if (c < 0xC2) return 0; }
    else if ((c & 0xF0) == 0xE0) extra = 2;
    else if ((c & 0xF8) == 0xF0) { extra = 3; if (c > 0xF4) return 0; }
    else return 0;
    if (i + (size_t)extra >= n) return 0;
    for (int k = 1; k <= extra; k++)
      if ((s[i + k] & 0xC0) != 0x80) return 0;
    i += (size_t)extra + 1;
  }
  return 1;
}

/* GET url and return a guaranteed-UTF-8 body (caller frees), or NULL. */
static char *gm_fetch_utf8(const source_ctx *ctx, const char *url, const char *tag) {
  char *raw = jo_get(ctx, url, NULL, tag);
  if (!raw) return NULL;
  size_t len = strlen(raw);
  if (gm_is_utf8((const unsigned char *)raw, len)) return raw;
  char *conv = csv_decode_sjis(raw, len);
  free(raw);
  if (conv) fprintf(stderr, "[%s] transcoded Shift_JIS -> UTF-8\n", tag);
  return conv;
}

/* Anchor scan over an already-decoded page.
 *  href_must : if set, keep only hrefs containing this substring.
 *  query     : if set, keep only anchors whose text or href contains it.
 * Skips in-page nav anchors (href starting '#') — those produced rows titled
 * "skip to main content" in GEPS / LOCAL_TENDERS / CUSTOMS_TRADE.
 *
 * 2026-12-23: anchors are found by lib/htmlparse's html_anchor_next(), the
 * tree's one anchor scanner. This file had its own copy that matched only the
 * literal `<a ` and `href="`, so an upper-case `<A HREF=…>` (the House of
 * Representatives' and customs.go.jp's Domino/legacy markup), a single-quoted
 * or unquoted href, an anchor written `<a\nhref=` and any href over 800 bytes
 * were never seen: records discarded with no notice (rule 2). A relative href
 * is resolved against the page's own URL (pw_resolve_url); the old
 * `base + href` concatenation turned `index.htm` into `https://hostindex.htm`.
 * An absolute or root-relative href resolves to exactly the link it always
 * had, so those rows keep their uid. */
static int gm_scan_anchors(intel_sink *sink, const char *html, const char *url,
                           const char *href_must, const char *service,
                           const char *record_type, const char *base,
                           const char *query, int max, const char *tag) {
  int emitted = 0, matched = 0;
  /* The dedupe table used to be `char *seen[64]` with `if (nseen < 64)`
   * guarding the insert, so on a listing with more than 64 distinct hrefs the
   * table stopped recording: every later href compared against a stale window
   * and a link that repeated in a sidebar came back through as a second row.
   * lib/seenset.h is the tree's one growable seen-set and it costs nothing to
   * use (docs/SOURCE_EXHAUSTIVENESS.md — fixed rings are a recurring
   * violation).
   *
   * The scan also no longer STOPS at `max`. It keeps walking so `matched`
   * counts every anchor that passed the filters, which is what makes the
   * bound below disclosable instead of silent. */
  seen_set seen = {0};
  html_anchor a;
  const char *p = html;
  while ((p = html_anchor_next(p, &a)) != NULL) {
    if (a.text_len < 3) continue;
    char *href = malloc(a.href_len + 1);
    if (!href) break;
    memcpy(href, a.href, a.href_len);
    href[a.href_len] = 0;
    const char *text = a.text;
    if (href[0] == '#' ||                                  /* in-page nav */
        (href_must && !strstr(href, href_must)) ||
        (query && *query && !strstr(text, query) && !strstr(href, query)) ||
        !seen_add(&seen, href)) {                   /* already emitted this href */
      free(href);
      continue;
    }
    matched++;
    if (max > 0 && emitted >= max) { free(href); continue; } /* counted, not emitted */

    char *link = pw_resolve_url(url, href, PW_RESOLVE_PATHS);
    if (!link) {
      size_t ll = strlen(base ? base : "") + strlen(href) + 1;
      link = malloc(ll);
      if (!link) { free(href); break; }
      if (!strncmp(href, "http", 4)) snprintf(link, ll, "%s", href);
      else snprintf(link, ll, "%s%s", base ? base : "", href);
    }

    cJSON *props = cJSON_CreateObject();
    cJSON_AddStringToObject(props, "service", service);
    if (query) cJSON_AddStringToObject(props, "query", query);
    cJSON_AddStringToObject(props, "href", link);
    cJSON_AddBoolToObject(props, "success", 1);
    char *pj = cJSON_PrintUnformatted(props);
    cJSON_Delete(props);

    intel_item it = {0};
    it.remote_key      = link;
    it.title           = text;
    it.link            = link;
    it.lang            = "ja";
    it.record_type     = record_type;
    it.properties_json = pj;
    it.tags_json       = "[\"osint-search\",\"gov-money\"]";
    if (sink->emit(sink, &it) >= 0) emitted++;
    free(pj);
    free(link);
    free(href);
  }
  seen_free(&seen);
  fprintf(stderr, "[%s] emitted %d of %d matching link(s)\n", tag, emitted,
          matched);
  /* These portals are index pages, so the per-service `max` is a bound on a
   * view of them. A bound is allowed; an invisible one is not — say how many
   * links the page actually offered. */
  if (max > 0 && matched > emitted)
    jo_trunc_notice_scoped(sink, service, tag, url, emitted, matched,
                           "the per-service link bound stopped this scrape "
                           "before every matching link on the index page was "
                           "emitted",
                           "raise the max argument for this service in "
                           "gov_money.c");
  return emitted;
}

/* Fetch + scan. A refused or missing page is a failure, not an empty listing
 * (rule 1): the caller returns -1 and the scheduler files
 * collector-fetch-failure. */
static int gm_emit_anchors(const source_ctx *ctx, intel_sink *sink,
                           const char *url, const char *href_must,
                           const char *service, const char *record_type,
                           const char *base, const char *query,
                           int max, const char *tag) {
  char *html = gm_fetch_utf8(ctx, url, tag);
  if (!html) return -1;
  int r = gm_scan_anchors(sink, html, url, href_must, service, record_type,
                          base, query, max, tag);
  free(html);
  return r;
}

static int run_polifunds(const source_ctx *ctx, intel_sink *sink) {
  /* Scheduled feed: only the report pages themselves — the site header and
   * language selector links on this page are chrome, never records. A failed
   * fetch returns -1 (rule 1). */
  return gm_emit_anchors(ctx, sink,
    "https://www.soumu.go.jp/senkyo/seiji_s/seijishikin/",
    "/senkyo/seiji_s/seijishikin/reports/",
    "Political Funds", "political-funds-report", "https://www.soumu.go.jp",
    NULL, 0, "polifunds") < 0 ? -1 : 0;
}

/* ---- ASSET_DISCLOSURE: the viewing procedure (scheduled feed) -------------
 * 2026-12-17: the old /statics/shiryo/sisan.htm returns 404; the page is
 * /statics/tetuzuki/sisan.htm ("衆議院議員の資産等報告書等の閲覧(資産公開)案内").
 *
 * 2026-12-23: as an entity pivot this row scraped that page's anchors and
 * filtered them by the entity. The only anchor it admitted was the breadcrumb
 * "各種手続" (site chrome, stored as an asset-disclosure record), and for any
 * member's name it answered empty. That empty was false in the way that
 * matters: the reports exist, but only on paper, viewable in person in the
 * 衆議院第一議員会館 reading room, and the page names no member at all. An
 * empty for a person read as "no assets declared".
 *
 * So the row is a weekly feed of the procedure itself: ONE record, the page's
 * own heading as title and its content text (what is viewable, where, when,
 * how many years back, whom to ask) as summary, the page as link. Nothing is
 * composed here: every word is the page's. A page without its content
 * container (div#MainContentsArea2) is not this page: -1 (rule 1). */
static const char ASSETS_URL[] =
  "https://www.shugiin.go.jp/internet/itdb_annai.nsf/html/statics/tetuzuki/sisan.htm";

static int gm_emit_asset_procedure(intel_sink *sink, const char *html,
                                   const char *url) {
  const char *c = html ? strstr(html, "id=\"MainContentsArea2\"") : NULL;
  if (!c) return -1;
  const char *gt = strchr(c, '>');
  if (!gt) return -1;
  const char *end = strstr(gt, "<!-- フッターここから -->");
  if (!end) end = strstr(gt, "id=FooterBlock");
  if (!end) end = gt + strlen(gt);
  size_t n = (size_t)(end - gt - 1);
  char *raw = malloc(n + 1);
  if (!raw) return -1;
  memcpy(raw, gt + 1, n);
  raw[n] = 0;
  char h1[512] = "";
  html_tag(raw, "h1", h1, sizeof h1);
  char *title = html_strip(h1);
  char *text = html_strip(raw);
  free(raw);
  int emitted = -1;
  if (title && *title && text && *text) {
    cJSON *props = cJSON_CreateObject();
    cJSON_AddStringToObject(props, "service", "Diet Asset Disclosure");
    cJSON_AddStringToObject(props, "endpoint", url);
    cJSON_AddStringToObject(props, "text", text);
    cJSON_AddBoolToObject(props, "success", 1);
    char *pj = cJSON_PrintUnformatted(props);
    cJSON_Delete(props);
    intel_item it = {0};
    it.remote_key      = url;
    it.title           = title;
    it.summary         = text;
    it.link            = url;
    it.lang            = "ja";
    it.record_type     = "asset-disclosure-procedure";
    it.properties_json = pj;
    it.tags_json       = "[\"osint-search\",\"gov-money\",\"procedure\"]";
    emitted = sink->emit(sink, &it) >= 0 ? 1 : 0;
    free(pj);
  }
  free(title);
  free(text);
  return emitted;
}

static int run_assets(const source_ctx *ctx, intel_sink *sink) {
  char *html = gm_fetch_utf8(ctx, ASSETS_URL, "assets");
  if (!html) return -1;
  int r = gm_emit_asset_procedure(sink, html, ASSETS_URL);
  free(html);
  if (r < 0) {
    fprintf(stderr, "[assets] the procedure's content container is not on the page\n");
    return -1;
  }
  fprintf(stderr, "[assets] emitted %d procedure record\n", r);
  return 0;
}

static int run_geps(const source_ctx *ctx, intel_sink *sink) {
  char *q = (ctx->entity && *ctx->entity) ? jo_urlencode(ctx->entity) : NULL;
  char url[640];
  if (q) { snprintf(url, sizeof url, "https://www.p-portal.go.jp/pps-web-biz/UAA01/OAA0101?keyword=%s", q); free(q); }
  else snprintf(url, sizeof url, "https://www.p-portal.go.jp/pps-web-biz/UAA01/OAA0101");
  return gm_emit_anchors(ctx, sink, url, NULL, "GEPS Procurement", "gov-tender",
                  "https://www.p-portal.go.jp",
                  (ctx->entity && *ctx->entity) ? ctx->entity : NULL, 30, "geps") < 0 ? -1 : 0;
}

static int run_tenders(const source_ctx *ctx, intel_sink *sink) {
  /* Aggregated local-government tender notices via the open-data CKAN catalog
   * (real listing of bid/award datasets). Entity filters by keyword. */
  char *q = (ctx->entity && *ctx->entity) ? jo_urlencode(ctx->entity) : jo_urlencode("入札");
  if (!q) return 0;
  char url[640];
  snprintf(url, sizeof url, "https://www.geps.go.jp/bizportal/searchKoukoku?keyword=%s", q);
  free(q);
  return gm_emit_anchors(ctx, sink, url, NULL, "Local Tenders", "local-tender",
                  "https://www.geps.go.jp",
                  (ctx->entity && *ctx->entity) ? ctx->entity : NULL, 30, "tenders") < 0 ? -1 : 0;
}

/* Index-page anchor scrape of the trade-statistics section. customs.go.jp
 * serves Shift_JIS with no charset header - gm_emit_anchors() sniffs and
 * transcodes. NOTE: these rows are the section's link labels, NOT import/
 * export statistics; the real numbers sit behind the e-Stat query forms. */
static int run_customs(const source_ctx *ctx, intel_sink *sink) {
  return gm_emit_anchors(ctx, sink,
    "https://www.customs.go.jp/toukei/info/index.htm", "/toukei/",
    "Customs Trade Statistics", "trade-statistics", "https://www.customs.go.jp",
    NULL, 0, "customs") < 0 ? -1 : 0;
}

#define DEF(SYM, ID, NAME, NAMEJA, RUN, CAT, TYPE, URL, DESC, FREE) \
  static const source_def SYM = { .id = ID, .collector = "osint_" CAT, .name = NAME, \
    .name_ja = NAMEJA, .update_interval_sec = 0, .run = RUN, .category = CAT, \
    .type = TYPE, .url = URL, .description = DESC, .layer = NULL, .free_tier = FREE }; \
  REGISTER_SOURCE(SYM)

/* Scheduled feeds (2026-12-13 measurement, rule 3): these listing pages do
 * not answer an entity; they are run on an interval with no entity. */
#define FEDEF(SYM, ID, NAME, NAMEJA, RUN, CAT, TYPE, URL, DESC, FREE) \
  static const source_def SYM = { .id = ID, .collector = "osint_" CAT, .name = NAME, \
    .name_ja = NAMEJA, .update_interval_sec = 86400, .run = RUN, \
    .kind = SOURCE_KIND_FEED, .category = CAT, \
    .type = TYPE, .url = URL, .description = DESC, .layer = NULL, .free_tier = FREE }; \
  REGISTER_SOURCE(SYM)

DEF(jgrants_def, "JGRANTS", "jGrants Subsidies", "jGrants 補助金", run_jgrants,
    "government", "api", "https://www.jgrants-portal.go.jp/",
    "Government subsidy programs & recipients (keyword pivot, LIVE API)", 1);
FEDEF(polifunds_def, "POLITICAL_FUNDS", "Political Funds Reports", "政治資金収支報告書",
    run_polifunds, "government", "scraped", "https://www.soumu.go.jp/",
    "Political funds and party-funding report pages (publication index feed)", 1);
/* ASSET_DISCLOSURE (2026-12-23): a weekly feed of the viewing procedure, not
 * an entity pivot. The reports are paper only, so no member's name can be
 * answered here, and an empty for a person would read as "nothing declared";
 * see run_assets(). The procedure page changes rarely: 7 days. */
static const source_def assets_def = {
  .id = "ASSET_DISCLOSURE", .collector = "osint_" "government",
  .name = "Diet Asset Disclosures", .name_ja = "国会議員 資産公開",
  .update_interval_sec = 604800, .run = run_assets,
  .kind = SOURCE_KIND_FEED,
  .category = "government", .type = "scraped",
  .url = "https://www.shugiin.go.jp/",
  .description = "House of Representatives asset-report viewing procedure (資産等報告書等の閲覧案内): the reports are on paper, viewable in person only; one procedure record (feed)",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(assets_def)
DEF(geps_def, "GEPS_PROCUREMENT", "GEPS Procurement", "政府電子調達 調達ポータル",
    run_geps, "government", "scraped", "https://www.p-portal.go.jp/",
    "Central-government tenders, bidders, awards & contract values", 1);
DEF(tenders_def, "LOCAL_TENDERS", "Local Government Tenders", "自治体 入札・契約結果",
    run_tenders, "government", "scraped", "https://www.geps.go.jp/",
    "Local-government tenders & awarded vendors (keyword pivot)", 1);
FEDEF(customs_def, "CUSTOMS_TRADE", "Customs Trade Statistics", "税関 貿易統計",
    run_customs, "economy", "scraped", "https://www.customs.go.jp/",
    "Japan Customs trade-statistics section index: search, statistical tables and press releases (link feed)", 1);
