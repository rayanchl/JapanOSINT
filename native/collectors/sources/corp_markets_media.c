/* collectors/osint/sources/corp_markets_media.c
 * OSINT services — market signals, regulator registries & press wires.
 *   • PR TIMES    — LIVE: parses the public RSS of press releases; with an
 *                   entity, filters to releases mentioning the company.
 *   • JPX short   — anchor scrape of the short-selling balance report index
 *                   (surfaces the real published report files).
 *   • FSA registry— anchor scrape of the licensed financial-business list.
 *   • iTownpage   — anchor scrape of the business directory search.
 * Real fetch or honest empty. */
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "_jp_osint.inc"

/* ---- PR TIMES press-release RSS (LIVE, keyless) -------------------------- */
static int run_prtimes(const source_ctx *ctx, intel_sink *sink) {
  char *body = jo_get(ctx, "https://prtimes.jp/index.rdf", NULL, "prtimes");
  if (!body) return jo_fail_rc(jo_last_status(), 0);
  int emitted = 0;
  char *p = body, *e;
  /* Was `emitted < 30`: the RDF is already fetched, so a cap here throws away
   * press releases that arrived in the same document. */
  while ((e = strstr(p, "<item")) != NULL) {
    char *end = strstr(e, "</item>");
    if (!end) break;
    char saved = *end; *end = 0;
    char *cur = e; char *title = jo_tag_inner((const char **)&cur, "title");
    cur = e; char *link = jo_tag_inner((const char **)&cur, "link");
    cur = e; char *date = jo_tag_inner((const char **)&cur, "dc:date");
    cur = e; char *desc = jo_tag_inner((const char **)&cur, "description");
    *end = saved; p = end + 7;

    int keep = 1;
    if (ctx->entity && *ctx->entity)
      keep = (title && strstr(title, ctx->entity)) ||
             (desc && strstr(desc, ctx->entity));
    if (keep && title) {
      cJSON *props = cJSON_CreateObject();
      cJSON_AddStringToObject(props, "service", "PR TIMES");
      if (ctx->entity && *ctx->entity) cJSON_AddStringToObject(props, "query", ctx->entity);
      cJSON_AddBoolToObject(props, "success", 1);
      char *pj = cJSON_PrintUnformatted(props); cJSON_Delete(props);
      intel_item it = {0};
      it.remote_key = link ? link : title; it.title = title;
      it.summary = desc; it.link = link; it.published_at = date; it.lang = "ja";
      it.record_type = "press-release"; it.properties_json = pj;
      it.tags_json = "[\"osint-search\",\"press\"]";
      if (sink->emit(sink, &it) >= 0) emitted++;
      free(pj);
    }
    free(title); free(link); free(date); free(desc);
  }
  free(body);
  fprintf(stderr, "[prtimes] emitted %d\n", emitted);
  return 0;
}

/* ---- JPX short-selling balance reports (scheduled feed) ------------------- *
 * The daily index is a table: date | 空売り集計 PDF | 業種別集計 PDF. The PDF
 * anchors are icon-only (empty text), so jo_emit_anchors() skipped them and
 * the old scrape emitted the page's navigation menu instead. Read the table's
 * cells (lib/htmlparse html_table_parse) and emit one row per report PDF, the
 * link and its date/column taken from the same row. No entity: a feed. */
static int run_jpx_short(const source_ctx *ctx, intel_sink *sink) {
  static const char *const URL =
    "https://www.jpx.co.jp/markets/statistics-equities/short-selling/index.html";
  char *body = jo_get(ctx, URL, NULL, "jpx-short");
  if (!body) return jo_fail_rc(jo_last_status(), 0);
  html_table t;
  if (!html_table_parse(body, "-att/", 0, &t)) {
    /* A 200 page without the report table is not this feed (rule 1). */
    fprintf(stderr, "[jpx-short] no report table on the page\n");
    free(body);
    return -1;
  }
  int emitted = 0, start = 0;
  /* Skip the header row (日付 | 空売り集計 | 業種別集計) when present. */
  if (t.nrows > 0 && t.width >= 3 && !t.rows[0].cells[1].href &&
      !t.rows[0].cells[2].href)
    start = 1;
  for (int i = start; i < t.nrows; i++) {
    const html_row *r = &t.rows[i];
    if (r->ncells < 3) continue;
    const char *date = r->cells[0].text;
    if (!date || !*date) continue;
    char iso[16] = {0};
    size_t dl = strlen(date);
    if (dl >= 10 && date[4] == '/' && date[7] == '/') {
      snprintf(iso, sizeof iso, "%.4s-%.2s-%.2s", date, date + 5, date + 8);
    }
    for (int col = 1; col <= 2; col++) {
      const char *href = r->cells[col].href;
      if (!href || !*href) continue;
      const char *label = r->cells[col].text && *r->cells[col].text
                            ? r->cells[col].text
                            : (col == 1 ? "空売り集計" : "業種別集計");
      char link[900];
      if (!strncmp(href, "http", 4)) snprintf(link, sizeof link, "%s", href);
      else snprintf(link, sizeof link, "https://www.jpx.co.jp%s", href);
      cJSON *props = cJSON_CreateObject();
      if (!props) continue;
      cJSON_AddStringToObject(props, "service", "JPX_SHORT_SELLING");
      cJSON_AddStringToObject(props, "date", date);
      cJSON_AddStringToObject(props, "report", label);
      cJSON_AddStringToObject(props, "href", link);
      cJSON_AddStringToObject(props, "endpoint", URL);
      cJSON_AddBoolToObject(props, "success", 1);
      char *pj = cJSON_PrintUnformatted(props);
      cJSON_Delete(props);
      char title[360];
      snprintf(title, sizeof title, "%s %s", label, date);
      intel_item it = {0};
      it.remote_key = link;
      it.title = title;
      it.link = link;
      it.published_at = iso[0] ? iso : NULL;
      it.lang = "ja";
      it.record_type = "short-selling-report";
      it.properties_json = pj;
      it.tags_json = "[\"osint-search\",\"JPX_SHORT_SELLING\"]";
      if (sink->emit(sink, &it) >= 0) emitted++;
      free(pj);
    }
  }
  if (t.capped_rows || t.capped_width) {
    cJSON *x = cJSON_CreateObject();
    if (x) {
      cJSON_AddBoolToObject(x, "rows_capped", t.capped_rows != 0);
      cJSON_AddBoolToObject(x, "width_capped", t.capped_width != 0);
    }
    jo_truncation_notice_ex(sink, "JPX_SHORT_SELLING", NULL, emitted, -1,
                            "the HTML table parser capped this page",
                            "raise the parser bound in lib/htmlparse.c", x);
  }
  html_table_free(&t);
  free(body);
  fprintf(stderr, "[jpx-short] emitted %d\n", emitted);
  return 0;
}

/* ---- FSA licensed financial-business list (anchor scrape) ----------------- */
static int run_fsa_registry(const source_ctx *ctx, intel_sink *sink) {
  jo_emit_anchors(ctx, sink,
    "https://www.fsa.go.jp/menkyo/menkyoj/", NULL,
    "FSA Financial Business Registry", "fsa-registered-firm",
    "https://www.fsa.go.jp", (ctx->entity && *ctx->entity) ? ctx->entity : NULL,
    30, "fsa-registry");
  return 0;
}

/* ---- iTownpage business directory (anchor scrape) ------------------------- */
static int run_itownpage(const source_ctx *ctx, intel_sink *sink) {
  if (!ctx->entity || !*ctx->entity) return -1;
  char *q = jo_urlencode(ctx->entity); if (!q) return 0;
  char url[640];
  snprintf(url, sizeof url, "https://itp.ne.jp/keyword/?keyword=%s", q);
  free(q);
  jo_emit_anchors(ctx, sink, url, "/info/", "iTownpage", "business-listing",
                  "https://itp.ne.jp", NULL, 25, "itownpage");
  return 0;
}

static const source_def prtimes_def = {
  .id = "PRTIMES", .collector = "commercial",
  .name = "PR TIMES Press Releases", .name_ja = "PR TIMES プレスリリース",
  .update_interval_sec = 1800, .run = run_prtimes,
  .category = "commercial", .type = "api", .url = "https://prtimes.jp/",
  .description = "Press-release wire: funding, exec changes, partnerships (latest feed + entity filter)",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(prtimes_def)

static const source_def jpx_short_def = {
  .id = "JPX_SHORT_SELLING", .collector = "osint_" "economy",
  .name = "JPX Short-Selling Balances", .name_ja = "JPX 空売り残高報告",
  .update_interval_sec = 86400, .run = run_jpx_short,
  .kind = SOURCE_KIND_FEED,
  .category = "economy", .type = "scraped", .url = "https://www.jpx.co.jp/",
  .description = "JPX daily short-selling balance report PDFs by date (short-selling and by-industry tables)",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(jpx_short_def)

static const source_def fsa_registry_def = {
  .id = "FSA_FINBIZ_REGISTRY", .collector = "osint_" "government",
  .name = "FSA Financial Business Registry", .name_ja = "金融商品取引業者 登録一覧",
  .update_interval_sec = 0, .run = run_fsa_registry,
  .category = "government", .type = "scraped", .url = "https://www.fsa.go.jp/",
  .description = "Registered securities/advisory/fund/money-lender firms (FSA license lists)",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(fsa_registry_def)

static const source_def itownpage_def = {
  .id = "ITOWNPAGE", .collector = "osint_" "commercial",
  .name = "iTownpage Directory", .name_ja = "iタウンページ",
  .update_interval_sec = 0, .run = run_itownpage,
  .category = "commercial", .type = "scraped", .url = "https://itp.ne.jp/",
  .description = "Business (and legacy residential) directory by name/address/phone (entity pivot)",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(itownpage_def)
