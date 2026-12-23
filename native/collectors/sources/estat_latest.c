/* collectors/sources/estat_latest.c
 *
 * e-Stat (政府統計の総合窓口) latest-edition dataset collectors.
 *
 * Three scheduled sources resolve the newest publication date from an e-Stat
 * dataset listing that actually has a data file (fileKind 0 = EXCEL,
 * 1 = CSV, 4 = EXCEL閲覧用; kind 2 = PDF is not data), collect every data
 * file belonging to that publication date across the listing pages, and emit
 * every non-empty row of each CSV / every worksheet of each XLSX workbook.
 *
 * House rule 1 (never fabricate): the only records emitted are rows parsed
 * from files actually downloaded; a refused/failed fetch is recorded via
 * jo_failset and a run that stored nothing returns -1.
 *
 * House rule 2 (never discard): all rows are emitted, including header rows
 * and the multi-row metadata headers Japanese government CSVs carry; XLSX is
 * read through every sheet (xlsx_sheet_names + xlsx_to_csv), never sheet 0
 * alone. Every cell of a row is preserved verbatim in properties.cells. Only
 * a row whose every cell is the empty string is skipped. The listing page
 * guard (10 pages) and any partial download/sheet failure are disclosed in
 * band with collector-truncation-notice / collector-fetch-failure rows.
 *
 * Listing format (measured 2026-12-24):
 *   https://www.e-stat.go.jp/stat-search/files?page=<n>&toukei=<code>&layout=dataset
 *   <article class="stat-resource_list-item ..."> ... 調査年月 ... 公開（更新）日 YYYY-MM-DD
 *     <a ... class="... stat-resource_list-highlight ...">title</a>
 *     <a href="/stat-search/file-download?statInfId=<id>&fileKind=<n>">
 *
 * Files (measured):
 *   CSV bytes are CP932 despite a text/csv;charset=UTF-8 Content-Type and
 *   carry multi-row headers. XLSX workbooks have several sheets and multi-row
 *   headers. Direct download:
 *   https://www.e-stat.go.jp/stat-search/file-download?statInfId=<id>&fileKind=<n>
 */
#include "source.h"
#include "lib/feedlib.h"
#include "lib/csv.h"
#include "lib/xlsx.h"
#include "lib/htmlparse.h"
#include "lib/jocore.h"
#include "third_party/cJSON.h"
#include "_partial_failure.inc"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ESTAT_ORIGIN   "https://www.e-stat.go.jp"
#define ESTAT_LIST_FMT ESTAT_ORIGIN "/stat-search/files?page=%d&toukei=%.16s&layout=dataset"
#define ESTAT_DL_FMT   ESTAT_ORIGIN "/stat-search/file-download?statInfId=%.24s&fileKind=%d"

/* Measured page size of e-Stat's dataset listing: 50 items per page. Used
 * only to tell a full final page (possibly more pages pending, so the page
 * guard really truncated) from a short final page (the listing ended). */
#define ESTAT_PAGE_SIZE 50

/* Runaway guard: 10 listing pages. Reaching it while still on the chosen
 * publication date is disclosed with a collector-truncation-notice. */
#define ESTAT_MAX_PAGES 10 /* exhaustive-ok: listing page guard; hitting it files a collector-truncation-notice */

typedef struct {
  char id[32];
  int  kind;
} estat_link;

typedef struct {
  char date[11];        /* YYYY-MM-DD 公開（更新）日 */
  char period[128];     /* 調査年月 */
  char series[512];     /* listing breadcrumb */
  char title[1024];     /* dataset title on the listing */
  estat_link *links;    /* file-download links inside this article */
  int nlinks, lcap;
} estat_item;

typedef struct {
  estat_item *items;
  int n, cap;
} estat_list;

typedef struct {
  const char *id;           /* source_def id */
  const char *code;         /* e-Stat toukei code */
  const char *survey_name;
  const char *record_type;
  const char *tags;
} estat_survey;

typedef struct {
  int    rc;       /* http_request return (0 = exchange completed) */
  long   status;   /* HTTP status, or FEED_ST_TRANSPORT on a hard failure */
  char  *body;
  size_t len;
} estat_http;

/* ------------------------------------------------------------------ utils */

static int estat_is_data_kind(int kind) {
  return kind == 0 || kind == 1 || kind == 4;
}

static int estat_is_digit(char c) { return c >= '0' && c <= '9'; }

static char *estat_slice_dup(const char *p, size_t n) {
  char *s = (char *)malloc(n + 1);
  if (!s) return NULL;
  memcpy(s, p, n);
  s[n] = 0;
  return s;
}

/* Strip tags, decode the entities e-Stat's listing uses, collapse runs of
 * ASCII whitespace and trim. Returns a malloc'd string (caller frees). */
static char *estat_html_text(const char *p, size_t n) {
  char *out = (char *)malloc(n + 1);
  if (!out) return NULL;
  size_t w = 0;
  int in_tag = 0, pending_ws = 0, started = 0;
  for (size_t i = 0; i < n; i++) {
    char c = p[i];
    if (in_tag) {
      if (c == '>') in_tag = 0;
      continue;
    }
    if (c == '<') { in_tag = 1; pending_ws = 1; continue; }
    if (c == '&') {
      size_t rem = n - i;
      const char *rep = NULL;
      size_t rl = 0;
      if (rem >= 6 && !strncmp(p + i, "&nbsp;", 6)) { rep = " "; rl = 6; }
      else if (rem >= 5 && !strncmp(p + i, "&amp;", 5)) { rep = "&"; rl = 5; }
      else if (rem >= 4 && !strncmp(p + i, "&lt;", 4)) { rep = "<"; rl = 4; }
      else if (rem >= 4 && !strncmp(p + i, "&gt;", 4)) { rep = ">"; rl = 4; }
      else if (rem >= 6 && !strncmp(p + i, "&quot;", 6)) { rep = "\""; rl = 6; }
      else if (rem >= 5 && !strncmp(p + i, "&#39;", 5)) { rep = "'"; rl = 5; }
      else if (rem >= 6 && !strncmp(p + i, "&apos;", 6)) { rep = "'"; rl = 6; }
      if (rep) {
        i += rl - 1;
        if (rep[0] == ' ') {
          pending_ws = 1;
        } else {
          if (pending_ws && started) out[w++] = ' ';
          pending_ws = 0;
          started = 1;
          out[w++] = rep[0];
        }
        continue;
      }
    }
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') {
      pending_ws = 1;
      continue;
    }
    if (pending_ws && started) out[w++] = ' ';
    pending_ws = 0;
    started = 1;
    out[w++] = c;
  }
  out[w] = 0;
  return out;
}

/* Find a YYYY-MM-DD date with digit boundaries and a valid month/day. */
static int estat_parse_iso_date(const char *s, char out[11]) {
  size_t n = strlen(s);
  for (size_t i = 0; i + 10 <= n; i++) {
    if (i > 0 && estat_is_digit(s[i - 1])) continue;
    if (!(estat_is_digit(s[i]) && estat_is_digit(s[i + 1]) &&
          estat_is_digit(s[i + 2]) && estat_is_digit(s[i + 3])))
      continue;
    if (s[i + 4] != '-' || s[i + 7] != '-') continue;
    if (!(estat_is_digit(s[i + 5]) && estat_is_digit(s[i + 6]) &&
          estat_is_digit(s[i + 8]) && estat_is_digit(s[i + 9])))
      continue;
    if (i + 10 < n && estat_is_digit(s[i + 10])) continue;
    int mo = (s[i + 5] - '0') * 10 + (s[i + 6] - '0');
    int da = (s[i + 8] - '0') * 10 + (s[i + 9] - '0');
    if (mo < 1 || mo > 12 || da < 1 || da > 31) continue;
    memcpy(out, s + i, 10);
    out[10] = 0;
    return 1;
  }
  return 0;
}

static int estat_href_contains(const char *h, size_t hl, const char *needle) {
  size_t nl = strlen(needle);
  if (!h || hl < nl || nl == 0) return 0;
  for (size_t i = 0; i + nl <= hl; i++)
    if (!memcmp(h + i, needle, nl)) return 1;
  return 0;
}

/* Parse statInfId=<digits> and fileKind=<int> out of a file-download href. */
static void estat_parse_file_href(const char *href, char id_out[32], int *kind_out) {
  id_out[0] = 0;
  *kind_out = -1;
  const char *p = strstr(href, "statInfId=");
  if (!p) return;
  p += strlen("statInfId=");
  size_t k = 0;
  while (estat_is_digit(p[k]) && k < 31) {
    id_out[k] = p[k];
    k++;
  }
  if (k == 0 || estat_is_digit(p[k])) { id_out[0] = 0; return; }
  id_out[k] = 0;
  const char *q = strstr(href, "fileKind=");
  if (!q) { id_out[0] = 0; return; }
  q += strlen("fileKind=");
  if (!estat_is_digit(*q)) { id_out[0] = 0; return; }
  int kind = 0, nd = 0;
  while (estat_is_digit(*q) && nd < 6) {
    kind = kind * 10 + (*q - '0');
    q++;
    nd++;
  }
  *kind_out = kind;
}

static int estat_item_add_link(estat_item *it, const char *id, int kind) {
  for (int i = 0; i < it->nlinks; i++)
    if (it->links[i].kind == kind && strcmp(it->links[i].id, id) == 0)
      return 0; /* same anchor repeated (icon + label): one download */
  if (it->nlinks == it->lcap) {
    int nc = it->lcap ? it->lcap * 2 : 2;
    estat_link *nl = (estat_link *)realloc(it->links, (size_t)nc * sizeof *nl);
    if (!nl) return -1;
    it->links = nl;
    it->lcap = nc;
  }
  snprintf(it->links[it->nlinks].id, sizeof it->links[it->nlinks].id,
           "%.31s", id);
  it->links[it->nlinks].kind = kind;
  it->nlinks++;
  return 0;
}

static int estat_has_data_link(const estat_item *it) {
  for (int i = 0; i < it->nlinks; i++)
    if (estat_is_data_kind(it->links[i].kind)) return 1;
  return 0;
}

static int estat_list_push(estat_list *l, estat_item *src) {
  if (l->n == l->cap) {
    int nc = l->cap ? l->cap * 2 : 64;
    estat_item *ni = (estat_item *)realloc(l->items, (size_t)nc * sizeof *ni);
    if (!ni) return -1;
    l->items = ni;
    l->cap = nc;
  }
  l->items[l->n++] = *src;
  memset(src, 0, sizeof *src);
  return 0;
}

static void estat_list_free(estat_list *l) {
  if (!l) return;
  for (int i = 0; i < l->n; i++) free(l->items[i].links);
  free(l->items);
  l->items = NULL;
  l->n = l->cap = 0;
}

/* ------------------------------------------------------------- HTML parse */

/* Parse one <article class="stat-resource_list-item ..."> inner HTML. */
static int estat_parse_article(const char *inner, int ilen, estat_item *it) {
  memset(it, 0, sizeof *it);
  char *art = estat_slice_dup(inner, (size_t)ilen);
  if (!art) return -1;

  char pub_date[11] = {0}, fallback_date[11] = {0};
  char fallback_period[128] = {0};
  const char *lp = art;
  const char *linner = NULL;
  int llen = 0, li_idx = 0;
  while ((lp = html_block(lp, "li", &linner, &llen))) {
    char *t = estat_html_text(linner, (size_t)llen);
    if (!t) { free(art); return -1; }
    if (li_idx == 1 && !it->series[0])
      jo_snprintf_utf8(it->series, sizeof it->series, "%s", t);
    if (li_idx == 2 && !fallback_period[0])
      jo_snprintf_utf8(fallback_period, sizeof fallback_period, "%s", t);

    char d[11];
    if (strstr(t, "公開") && estat_parse_iso_date(t, d))
      memcpy(pub_date, d, 11);
    if (li_idx == 3 && !pub_date[0] && estat_parse_iso_date(t, d))
      memcpy(pub_date, d, 11);
    if (!fallback_date[0] && estat_parse_iso_date(t, d))
      memcpy(fallback_date, d, 11);

    const char *pl = strstr(t, "調査年月");
    if (pl) {
      pl += strlen("調査年月");
      while (*pl == ' ' || *pl == '\t') pl++;
      if (*pl) jo_snprintf_utf8(it->period, sizeof it->period, "%s", pl);
    }
    free(t);
    li_idx++;
  }
  if (pub_date[0]) memcpy(it->date, pub_date, 11);
  else if (fallback_date[0]) memcpy(it->date, fallback_date, 11);
  if (!it->period[0] && fallback_period[0]) {
    const char *pl = strstr(fallback_period, "調査年月");
    if (pl) {
      pl += strlen("調査年月");
      while (*pl == ' ' || *pl == '\t') pl++;
      jo_snprintf_utf8(it->period, sizeof it->period, "%s", pl);
    } else {
      jo_snprintf_utf8(it->period, sizeof it->period, "%s", fallback_period);
    }
  }

  /* Dataset title: the anchor carrying stat-resource_list-highlight. */
  const char *hl = strstr(art, "stat-resource_list-highlight");
  if (hl) {
    const char *lt = hl;
    while (lt > art && *lt != '<') lt--;
    const char *gt = (lt < hl) ? strchr(lt, '>') : NULL;
    const char *cl = gt ? strstr(gt + 1, "</a>") : NULL;
    if (gt && cl) {
      char *t = estat_html_text(gt + 1, (size_t)(cl - (gt + 1)));
      if (t) {
        jo_snprintf_utf8(it->title, sizeof it->title, "%s", t);
        free(t);
      }
    }
  }
  if (!it->title[0]) {
    /* Fallback for a layout without the highlight class: the title link is
     * the anchor whose href names stat_infid (not file-download). */
    html_anchor a;
    const char *ap = art;
    while ((ap = html_anchor_next(ap, &a))) {
      if (a.href && estat_href_contains(a.href, a.href_len, "stat_infid=")) {
        jo_snprintf_utf8(it->title, sizeof it->title, "%s", a.text);
        break;
      }
    }
  }

  /* File-download links in this article. */
  html_anchor a;
  const char *ap = art;
  while ((ap = html_anchor_next(ap, &a))) {
    if (!a.href || !estat_href_contains(a.href, a.href_len, "file-download"))
      continue;
    char *href = estat_slice_dup(a.href, a.href_len);
    if (!href) { free(art); return -1; }
    char id[32];
    int kind = -1;
    estat_parse_file_href(href, id, &kind);
    free(href);
    if (id[0] && kind >= 0) {
      if (estat_item_add_link(it, id, kind) != 0) { free(art); return -1; }
    }
  }
  free(art);
  return 0;
}

/* Parse every <article> on one listing page and append the items to `list`.
 * Returns 0 on success, -1 on allocation failure. */
static int estat_parse_listing_page(const char *html, size_t len,
                                    estat_list *list, int *narticles_out) {
  char *body = estat_slice_dup(html, len);
  if (!body) return -1;
  const char *pos = body;
  const char *inner = NULL;
  int ilen = 0, narts = 0;
  while ((pos = html_block(pos, "article", &inner, &ilen))) {
    estat_item it;
    if (estat_parse_article(inner, ilen, &it) != 0) {
      estat_list_free(list);
      free(body);
      return -1;
    }
    narts++;
    if (!it.date[0] && it.nlinks == 0) {
      free(it.links);
      continue;
    }
    if (estat_list_push(list, &it) != 0) {
      free(it.links);
      estat_list_free(list);
      free(body);
      return -1;
    }
  }
  free(body);
  if (narticles_out) *narticles_out = narts;
  return 0;
}

/* ------------------------------------------------------------------ HTTP */

static estat_http estat_get(http_client *http, const char *url, int timeout_ms) {
  estat_http out = {0};
  http_response hr = {0};
  int rc = http_request(http, "GET", url, NULL, NULL, 0, timeout_ms, 2, &hr);
  out.rc = rc;
  out.body = hr.body; /* ownership transferred; caller frees with free() */
  out.len = hr.body_len;
  out.status = (rc == 0) ? hr.status : FEED_ST_TRANSPORT;
  return out;
}

/* --------------------------------------------------------------- emitting */

static int estat_emit_row(intel_sink *sink, const estat_survey *sv,
                          const estat_item *it, const estat_link *ln,
                          const char *dl_url, int sheet_index,
                          const char *sheet_name, int row_index,
                          const char *label, cJSON *row) {
  if (!sink || !sink->emit) return 0;

  char lab[161];
  jo_snprintf_utf8(lab, sizeof lab, "%s", label ? label : "");
  /* 1023 (file_title) + 3 (" | ") + 160 (label) < 1200: never truncated. */
  char title[1200];
  if (it->title[0] && lab[0])
    jo_snprintf_utf8(title, sizeof title, "%s | %s", it->title, lab);
  else if (it->title[0])
    jo_snprintf_utf8(title, sizeof title, "%s", it->title);
  else if (it->series[0] && lab[0])
    jo_snprintf_utf8(title, sizeof title, "%s | %s", it->series, lab);
  else if (it->series[0])
    jo_snprintf_utf8(title, sizeof title, "%s", it->series);
  else
    jo_snprintf_utf8(title, sizeof title, "%s", lab);

  char key[160];
  snprintf(key, sizeof key, "%.16s|%.10s|%.31s|%d|%d|%d",
           sv->code, it->date, ln->id, ln->kind, sheet_index, row_index);

  cJSON *p = cJSON_CreateObject();
  if (!p) return 0;
  cJSON_AddStringToObject(p, "survey", sv->code);
  cJSON_AddStringToObject(p, "survey_name", sv->survey_name);
  cJSON_AddStringToObject(p, "series", it->series);
  cJSON_AddStringToObject(p, "period", it->period);
  cJSON_AddStringToObject(p, "published_date", it->date);
  cJSON_AddStringToObject(p, "stat_inf_id", ln->id);
  cJSON_AddStringToObject(p, "file_title", it->title);
  cJSON_AddNumberToObject(p, "file_kind", (double)ln->kind);
  cJSON_AddStringToObject(p, "format", sheet_name ? "xlsx" : "csv");
  cJSON_AddNumberToObject(p, "sheet_index", (double)sheet_index);
  if (sheet_name) cJSON_AddStringToObject(p, "sheet_name", sheet_name);
  else cJSON_AddNullToObject(p, "sheet_name");
  cJSON_AddNumberToObject(p, "row_index", (double)row_index);
  cJSON *cells = cJSON_Duplicate(row, 1);
  if (cells) cJSON_AddItemToObject(p, "cells", cells);

  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);

  intel_item note = {0};
  note.remote_key      = key;
  note.title           = title;
  note.lang            = "ja";
  note.link            = dl_url;
  note.published_at    = it->date;
  note.record_type     = sv->record_type;
  note.properties_json = pj ? pj : "{}";
  note.tags_json       = sv->tags;
  int er = sink->emit(sink, &note);
  free(pj);
  return er >= 0 ? 1 : 0;
}

/* Emit one record per non-empty row of a parsed CSV (headers == 0). */
static void estat_emit_rows(intel_sink *sink, const estat_survey *sv,
                            const estat_item *it, const estat_link *ln,
                            const char *dl_url, int sheet_index,
                            const char *sheet_name, cJSON *rows,
                            long *stored) {
  int ridx = 0;
  cJSON *row;
  cJSON_ArrayForEach(row, rows) {
    if (!cJSON_IsArray(row)) {
      ridx++;
      continue;
    }
    int nonempty = 0;
    const char *label = NULL;
    for (cJSON *c = row->child; c; c = c->next) {
      if (cJSON_IsString(c) && c->valuestring) {
        if (c->valuestring[0]) {
          nonempty = 1;
          if (!label) label = c->valuestring;
        }
      } else {
        nonempty = 1; /* a non-string cell is content; never drop the row */
      }
    }
    if (nonempty) {
      if (estat_emit_row(sink, sv, it, ln, dl_url, sheet_index, sheet_name,
                         ridx, label, row))
        (*stored)++;
    }
    ridx++;
  }
}

/* ---------------------------------------------------------------- runner */

static int estat_run_survey(const source_ctx *ctx, intel_sink *sink,
                            const estat_survey *sv) {
  jo_failset fs;
  jo_failset_init(&fs);
  estat_list list = {0};
  char chosen[11] = {0};
  int pages_read = 0, stopped = 0, listing_failed = 0, cancelled = 0;
  int last_narts = 0;

  for (int page = 1; page <= ESTAT_MAX_PAGES; page++) {
    if (ctx->cancel && *ctx->cancel) { cancelled = 1; break; }
    char url[256];
    snprintf(url, sizeof url, ESTAT_LIST_FMT, page, sv->code);
    estat_http h = estat_get(ctx->http, url, 30000);
    int ok = (h.rc == 0 && h.status == 200 && h.body && h.len > 0);
    if (!ok) {
      jo_failset_note(&fs, url, 0,
                      h.rc != 0 ? FEED_ST_TRANSPORT : h.status,
                      (h.rc == 0 && h.status == 200) ? "empty body" : NULL);
      free(h.body);
      listing_failed = 1;
      break;
    }
    jo_failset_note(&fs, url, 1, 0, NULL);
    pages_read++;

    int page_start = list.n;
    int narts = 0;
    int pr = estat_parse_listing_page(h.body, h.len, &list, &narts);
    int looks_listing = (h.body && strstr(h.body, "stat-search") != NULL);
    free(h.body);
    if (pr != 0) {
      jo_failset_note(&fs, url, 0, FEED_ST_UNPARSED,
                      "could not parse listing HTML");
      listing_failed = 1;
      break;
    }
    last_narts = narts;
    if (narts == 0) {
      /* e-Stat answers a page past the end with 200 and the listing chrome
       * but no items; a 200 that is not the listing at all is a failed fetch,
       * not an honest end. */
      if (!looks_listing) {
        jo_failset_note(&fs, url, 0, FEED_ST_UNPARSED,
                        "HTTP 200 body is not the e-Stat listing page");
        listing_failed = 1;
        break;
      }
      stopped = 1;
      break;
    }

    /* Newest publication date on this page that has at least one data file.
     * The listing is newest-first; when page 1 carries only PDFs (e.g. an
     * ISA 正誤情報 item) the first data-bearing date can sit further down. */
    if (!chosen[0]) {
      for (int i = page_start; i < list.n; i++) {
        const estat_item *it = &list.items[i];
        if (it->date[0] && estat_has_data_link(it) &&
            (!chosen[0] || strcmp(it->date, chosen) > 0))
          memcpy(chosen, it->date, 11);
      }
    }
    /* Once the chosen date's items are done, this page carries a date older
     * than it (the listing is newest-first), so later pages cannot hold
     * another chosen-date item. */
    if (chosen[0]) {
      int older = 0;
      for (int i = page_start; i < list.n; i++) {
        const estat_item *it = &list.items[i];
        if (it->date[0] && strcmp(it->date, chosen) < 0) { older = 1; break; }
      }
      if (older) { stopped = 1; break; }
    }
  }

  int hit_cap = (chosen[0] && !stopped && !listing_failed && !cancelled &&
                 pages_read == ESTAT_MAX_PAGES && last_narts >= ESTAT_PAGE_SIZE);

  long chosen_files = 0;
  if (chosen[0]) {
    for (int i = 0; i < list.n; i++) {
      const estat_item *it = &list.items[i];
      if (strcmp(it->date, chosen) != 0) continue;
      for (int j = 0; j < it->nlinks; j++)
        if (estat_is_data_kind(it->links[j].kind)) chosen_files++;
    }
  }

  long stored = 0;

  /* Download and parse every data file (fileKind 0/1/4) of the chosen date.
   * PDFs (kind 2) are not data files and are skipped. */
  for (int i = 0; chosen[0] && i < list.n && !cancelled; i++) {
    estat_item *it = &list.items[i];
    if (strcmp(it->date, chosen) != 0) continue;
    for (int j = 0; j < it->nlinks; j++) {
      estat_link *ln = &it->links[j];
      if (!estat_is_data_kind(ln->kind)) continue;
      if (ctx->cancel && *ctx->cancel) { cancelled = 1; break; }

      char dl[192];
      snprintf(dl, sizeof dl, ESTAT_DL_FMT, ln->id, ln->kind);
      estat_http h = estat_get(ctx->http, dl, 60000);
      int ok = (h.rc == 0 && h.status == 200 && h.body && h.len > 0);
      if (!ok) {
        jo_failset_note(&fs, dl, 0,
                        h.rc != 0 ? FEED_ST_TRANSPORT : h.status,
                        (h.rc == 0 && h.status == 200) ? "empty body" : NULL);
        free(h.body);
        continue;
      }

      if (ln->kind == 1) {
        /* CSV: CP932 bytes despite the UTF-8 charset header; multi-row
         * headers are rows like any other, kept verbatim. */
        char *text = csv_decode_charset(h.body, h.len, "CP932");
        int ok_csv = 0;
        if (text) {
          cJSON *rows = csv_parse(text, 0);
          if (rows) {
            estat_emit_rows(sink, sv, it, ln, dl, 0, NULL, rows, &stored);
            cJSON_Delete(rows);
            ok_csv = 1;
          }
          free(text);
        }
        if (ok_csv) jo_failset_note(&fs, dl, 1, 0, NULL);
        else jo_failset_note(&fs, dl, 0, FEED_ST_UNPARSED, "CSV decode/parse failed");
      } else {
        /* XLSX (fileKind 0 or 4): every sheet, not just sheet 0. */
        char err[192];
        err[0] = 0;
        char *names = xlsx_sheet_names(h.body, h.len, err, sizeof err);
        if (!names) {
          jo_failset_note(&fs, dl, 0, FEED_ST_UNPARSED,
                          err[0] ? err : "not an xlsx workbook");
        } else if (!names[0]) {
          jo_failset_note(&fs, dl, 0, FEED_ST_UNPARSED,
                          "workbook reports no sheets");
          free(names);
        } else {
          int sheet_fail = 0;
          char fail_msg[192];
          fail_msg[0] = 0;
          int si = 0;
          char *p = names;
          for (;;) {
            char *nl = strchr(p, '\n');
            if (nl) *nl = 0;
            char *csv = NULL;
            size_t csvlen = 0;
            err[0] = 0;
            if (xlsx_to_csv(h.body, h.len, si, NULL, &csv, &csvlen,
                            err, sizeof err) == 0 && csv) {
              cJSON *rows = csv_parse(csv, 0);
              if (rows) {
                estat_emit_rows(sink, sv, it, ln, dl, si, p, rows, &stored);
                cJSON_Delete(rows);
              } else if (!sheet_fail) {
                sheet_fail = 1;
                jo_snprintf_utf8(fail_msg, sizeof fail_msg,
                                 "sheet %d (%s): parse failed", si, p);
              }
              free(csv);
            } else {
              if (!sheet_fail) {
                sheet_fail = 1;
                jo_snprintf_utf8(fail_msg, sizeof fail_msg,
                                 "sheet %d (%s): %s", si, p,
                                 err[0] ? err : "conversion failed");
              }
            }
            if (!nl) break;
            p = nl + 1;
            si++;
          }
          free(names);
          if (sheet_fail)
            jo_failset_note(&fs, dl, 0, FEED_ST_UNPARSED,
                            fail_msg[0] ? fail_msg : "xlsx sheet conversion failed");
          else
            jo_failset_note(&fs, dl, 1, 0, NULL);
        }
      }
      free(h.body);
    }
  }

  if (hit_cap) {
    char q[128];
    snprintf(q, sizeof q, "%.32s|%.10s", sv->id, chosen);
    cJSON *extra = cJSON_CreateObject();
    if (extra) {
      cJSON_AddStringToObject(extra, "chosen_date", chosen);
      cJSON_AddNumberToObject(extra, "pages_read", (double)pages_read);
      cJSON_AddNumberToObject(extra, "page_cap", (double)ESTAT_MAX_PAGES);
      cJSON_AddNumberToObject(extra, "data_files_found", (double)chosen_files);
    }
    jo_truncation_notice_ex(
        sink, sv->id, q, stored, -1,
        "listing page cap (10) reached before the chosen publication date's "
        "items were confirmed complete",
        "raise ESTAT_MAX_PAGES in native/collectors/sources/estat_latest.c",
        extra);
  }

  char scope[64];
  if (chosen[0]) snprintf(scope, sizeof scope, "latest|%.10s", chosen);
  else snprintf(scope, sizeof scope, "listing");
  int frc = jo_failset_rc(&fs, stored);
  jo_failset_flush(&fs, sink, sv->id, scope, stored);

  estat_list_free(&list);
  return frc;
}

/* ---------------------------------------------------------------- sources */

static const estat_survey SV_MEDICAL = {
  .id = "estat-medical-latest",
  .code = "00450021",
  .survey_name = "医療施設調査",
  .record_type = "estat-medical-row",
  .tags = "[\"estat\",\"health\",\"statistics\"]",
};
static const estat_survey SV_ISA = {
  .id = "estat-isa-latest",
  .code = "00450048",
  .survey_name = "社会医療診療行為別統計",
  .record_type = "estat-isa-row",
  .tags = "[\"estat\",\"health\",\"statistics\"]",
};
static const estat_survey SV_CORRECTIONS = {
  .id = "estat-corrections-latest",
  .code = "00250005",
  .survey_name = "矯正統計",
  .record_type = "estat-corrections-row",
  .tags = "[\"estat\",\"safety\",\"statistics\"]",
};

static int estat_run_medical(const source_ctx *ctx, intel_sink *sink) {
  return estat_run_survey(ctx, sink, &SV_MEDICAL);
}
static int estat_run_isa(const source_ctx *ctx, intel_sink *sink) {
  return estat_run_survey(ctx, sink, &SV_ISA);
}
static int estat_run_corrections(const source_ctx *ctx, intel_sink *sink) {
  return estat_run_survey(ctx, sink, &SV_CORRECTIONS);
}

static const source_def estat_medical_latest_def = {
  .id = "estat-medical-latest",
  .collector = "health",
  .name = "e-Stat Medical Facility Survey (latest edition)",
  .name_ja = "医療施設調査（最新公表）",
  .update_interval_sec = 604800,
  .run = estat_run_medical,
  .category = "health",
  .type = "dataset",
  .url = "https://www.e-stat.go.jp/stat-search/files?toukei=00450021&layout=dataset",
  .description = "Latest published edition of the MHLW Medical Facility Survey "
                 "on e-Stat: every data file (XLSX/CSV) of the newest "
                 "publication date, every row of every sheet preserved.",
  .free_tier = 1,
};

static const source_def estat_isa_latest_def = {
  .id = "estat-isa-latest",
  .collector = "health",
  .name = "e-Stat Social Medical Care Activity Statistics (latest edition)",
  .name_ja = "社会医療診療行為別統計（最新公表）",
  .update_interval_sec = 604800,
  .run = estat_run_isa,
  .category = "health",
  .type = "dataset",
  .url = "https://www.e-stat.go.jp/stat-search/files?toukei=00450048&layout=dataset",
  .description = "Latest published edition of the MHLW Social Medical Care "
                 "Activity Statistics (ISA) on e-Stat: every data file "
                 "(XLSX/CSV) of the newest publication date, every row kept.",
  .free_tier = 1,
};

static const source_def estat_corrections_latest_def = {
  .id = "estat-corrections-latest",
  .collector = "safety",
  .name = "e-Stat Correction Statistics (latest edition)",
  .name_ja = "矯正統計（最新公表）",
  .update_interval_sec = 604800,
  .run = estat_run_corrections,
  .category = "safety",
  .type = "dataset",
  .url = "https://www.e-stat.go.jp/stat-search/files?toukei=00250005&layout=dataset",
  .description = "Latest published edition of the MOJ Correction Statistics "
                 "on e-Stat: every data file (XLSX/CSV) of the newest "
                 "publication date, every row of every sheet preserved.",
  .free_tier = 1,
};

REGISTER_SOURCE(estat_medical_latest_def)
REGISTER_SOURCE(estat_isa_latest_def)
REGISTER_SOURCE(estat_corrections_latest_def)
