/* collectors/sources/nies_open_data.c
 *
 * Two hand-written NIES datasets, each resolving its latest published edition
 * live from the publisher's index page (never a frozen filename):
 *
 * 1. nies-tenbou-gisplus — NIES 環境展望台 GIS+ yearly ZIP archives.
 *    Index: https://tenbou.nies.go.jp/gisplus/download.html
 *    The page lists ~166 relative ZIP links across six series: acid rain
 *    (ar), hazardous air pollutants (ha), dioxins (dx), traffic noise (tn),
 *    marine (me, with summer/fall components in early years), heatstroke (hs).
 *    This collector selects the newest available year per series (all links
 *    of that year, so marine summer/fall pairs are both kept when present),
 *    downloads each selected ZIP, iterates EVERY member with zip_iter()
 *    (skipping only directory entries), decodes each member as UTF-8 when it
 *    is valid UTF-8 and as CP932 otherwise, and streams records one at a time
 *    with csv_record_end() + csv_parse(). It emits every non-empty row —
 *    headers and multi-row headers included — with all raw cells preserved.
 *    Scope is deliberately the newest yearly archive per series; the older
 *    years remain on the catalogue page and are not re-read each run.
 *
 * 2. nies-gio-ghg-inventory — NIES Greenhouse Gas Inventory Office workbooks.
 *    Index: https://www.nies.go.jp/gio/archive/ghgdata/index.html
 *    Selects the newest confirmed and newest provisional L5-7gas GIOweb
 *    workbook links by the year in the filename (version breaks ties), and
 *    additionally resolves the newest NID year page from
 *    https://www.nies.go.jp/gio/archive/nirdata/index.html and reads its
 *    chapter workbooks. Every worksheet of each selected workbook is read
 *    with xlsx_sheet_names() + xlsx_to_csv(); every non-empty row is emitted
 *    with its raw cells (multi-row headers included). Scope is the latest
 *    editions only, not the whole historical archive.
 *
 * Failures of individual archives, ZIP members, workbooks, or worksheets are
 * disclosed in-band through _partial_failure.inc; a run that emits no rows is
 * reported with -1 (never a clean empty). */
#include "source.h"
#include "lib/feedlib.h"
#include "lib/htmlparse.h"
#include "lib/zipread.h"
#include "lib/xlsx.h"
#include "lib/csv.h"
#include "core/httpclient.h"
#include "third_party/cJSON.h"
#include "_partial_failure.inc"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NIES_PAGE_TIMEOUT_MS    30000
#define NIES_ARCHIVE_TIMEOUT_MS 180000
#define NIES_XLSX_TIMEOUT_MS    180000

#define TENBOU_INDEX_URL "https://tenbou.nies.go.jp/gisplus/download.html"
#define GIO_GHG_INDEX_URL "https://www.nies.go.jp/gio/archive/ghgdata/index.html"
#define GIO_NID_INDEX_URL "https://www.nies.go.jp/gio/archive/nirdata/index.html"

static char *nies_strndup(const char *s, size_t n) {
  char *o = malloc(n + 1);
  if (!o) return NULL;
  memcpy(o, s, n);
  o[n] = 0;
  return o;
}

static int ci_prefix(const char *s, size_t len, const char *prefix) {
  size_t n = strlen(prefix);
  if (len < n) return 0;
  for (size_t i = 0; i < n; i++)
    if (tolower((unsigned char)s[i]) != tolower((unsigned char)prefix[i]))
      return 0;
  return 1;
}

static int ci_ends_with(const char *s, size_t len, const char *suffix) {
  size_t n = strlen(suffix);
  if (len < n) return 0;
  return ci_prefix(s + len - n, n, suffix);
}

static int ci_contains_n(const char *s, size_t len, const char *needle) {
  size_t n = strlen(needle);
  if (!n) return 1;
  if (len < n) return 0;
  for (size_t i = 0; i + n <= len; i++)
    if (ci_prefix(s + i, len - i, needle)) return 1;
  return 0;
}

static const char *ci_find(const char *s, const char *needle) {
  size_t n = strlen(needle);
  if (!n) return s;
  for (; *s; s++)
    if (ci_prefix(s, n, needle)) return s;
  return NULL;
}

/* Last path segment of an absolute URL, query/fragment removed. */
static void url_last_segment(const char *url, const char **seg, size_t *seg_len) {
  *seg = url ? url : "";
  *seg_len = 0;
  if (!url) return;
  const char *p = url;
  const char *sch = strstr(url, "://");
  if (sch) {
    const char *slash = strchr(sch + 3, '/');
    p = slash ? slash + 1 : sch + 3 + strlen(sch + 3);
  }
  const char *end = p + strlen(p);
  for (const char *q = p; q < end; q++)
    if (*q == '?' || *q == '#') { end = q; break; }
  const char *b = p;
  for (const char *q = p; q < end; q++)
    if (*q == '/') b = q + 1;
  *seg = b;
  *seg_len = (size_t)(end - b);
}

/* Resolve an href (absolute, protocol-relative, root-relative, or relative)
 * against the page URL. Returns a malloc'd string or NULL. */
static char *nies_resolve_url(const char *base, const char *href, size_t href_len) {
  if (!base || !href || !href_len) return NULL;
  while (href_len && (*href == ' ' || *href == '\t' || *href == '\n' || *href == '\r')) {
    href++; href_len--;
  }
  while (href_len && (href[href_len - 1] == ' ' || href[href_len - 1] == '\t' ||
                      href[href_len - 1] == '\n' || href[href_len - 1] == '\r'))
    href_len--;
  if (!href_len) return NULL;
  if (href[0] == '#') return NULL;
  if (ci_prefix(href, href_len, "javascript:")) return NULL;
  if (ci_prefix(href, href_len, "mailto:")) return NULL;
  if (ci_prefix(href, href_len, "http://") || ci_prefix(href, href_len, "https://"))
    return nies_strndup(href, href_len);

  const char *sch = strstr(base, "://");
  if (!sch) return NULL;
  size_t scheme_len = (size_t)(sch - base);
  const char *auth = sch + 3;
  const char *auth_end = strchr(auth, '/');
  size_t origin_len = auth_end ? (size_t)(auth_end - base) : strlen(base);

  if (href_len >= 2 && href[0] == '/' && href[1] == '/') {
    char *o = malloc(scheme_len + 1 + href_len + 1);
    if (!o) return NULL;
    memcpy(o, base, scheme_len);
    o[scheme_len] = ':';
    memcpy(o + scheme_len + 1, href, href_len);
    o[scheme_len + 1 + href_len] = 0;
    return o;
  }
  if (href[0] == '/') {
    char *o = malloc(origin_len + href_len + 1);
    if (!o) return NULL;
    memcpy(o, base, origin_len);
    memcpy(o + origin_len, href, href_len);
    o[origin_len + href_len] = 0;
    return o;
  }
  while (href_len >= 2 && href[0] == '.' && href[1] == '/') {
    href += 2; href_len -= 2;
  }
  if (!href_len) return NULL;
  const char *last = strrchr(base, '/');
  size_t dir_len;
  if (last && (size_t)(last - base) >= origin_len)
    dir_len = (size_t)(last - base) + 1;
  else
    dir_len = origin_len;
  int add_slash = (dir_len == 0 || base[dir_len - 1] != '/');
  char *o = malloc(dir_len + (add_slash ? 1 : 0) + href_len + 1);
  if (!o) return NULL;
  memcpy(o, base, dir_len);
  size_t w = dir_len;
  if (add_slash) o[w++] = '/';
  memcpy(o + w, href, href_len);
  o[w + href_len] = 0;
  return o;
}

static int row_is_empty(const cJSON *row) {
  for (const cJSON *c = row ? row->child : NULL; c; c = c->next) {
    const char *s = (cJSON_IsString(c) && c->valuestring) ? c->valuestring : "";
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    if (*s) return 0;
  }
  return 1;
}

static void add_cells(cJSON *p, const cJSON *row) {
  cJSON *arr = cJSON_CreateArray();
  if (!arr) return;
  for (const cJSON *c = row ? row->child : NULL; c; c = c->next) {
    const char *s = (cJSON_IsString(c) && c->valuestring) ? c->valuestring : "";
    cJSON *v = cJSON_CreateString(s);
    if (v) cJSON_AddItemToArray(arr, v);
  }
  cJSON_AddItemToObject(p, "cells", arr);
}

/* ───────────────────────────── GIS+ tenbou ───────────────────────────── */

typedef struct {
  char *url;
  char series[32];
  char component[64];
  int year;
} tenbou_link;

static const struct { const char *code; const char *label; } TENBOU_SERIES[] = {
  {"ar", "acid rain"},
  {"ha", "hazardous air pollutants"},
  {"dx", "dioxins"},
  {"tn", "traffic noise"},
  {"me", "marine environment"},
  {"hs", "heatstroke"},
  {NULL, NULL}
};

static const char *tenbou_series_label(const char *code) {
  for (int i = 0; TENBOU_SERIES[i].code; i++)
    if (!strcmp(code, TENBOU_SERIES[i].code)) return TENBOU_SERIES[i].label;
  return code;
}

/* Parse a GIS+ ZIP URL such as .../ar/ar2020.zip, .../me/me1975summer.zip.
 * Accepts any leading-letter series code and a 4-digit year, retaining the
 * suffix between the year and ".zip" as the component. */
static int tenbou_parse_link(const char *url, char *series, size_t series_n,
                             int *year_out, char *component, size_t comp_n) {
  const char *seg;
  size_t slen;
  url_last_segment(url, &seg, &slen);
  if (slen < 7 || !ci_ends_with(seg, slen, ".zip")) return 0;
  size_t code_len = 0;
  while (code_len < slen && isalpha((unsigned char)seg[code_len])) code_len++;
  if (code_len < 2 || code_len >= series_n) return 0;
  size_t lim = slen - 4;                    /* start of ".zip" */
  size_t p = code_len;
  while (p < lim && (seg[p] == '_' || seg[p] == '-')) p++;
  if (p + 4 > lim) return 0;
  if (!(isdigit((unsigned char)seg[p]) && isdigit((unsigned char)seg[p + 1]) &&
        isdigit((unsigned char)seg[p + 2]) && isdigit((unsigned char)seg[p + 3])))
    return 0;
  int year = (seg[p] - '0') * 1000 + (seg[p + 1] - '0') * 100 +
             (seg[p + 2] - '0') * 10 + (seg[p + 3] - '0');
  if (year < 1900 || year > 2100) return 0;
  for (size_t i = 0; i < code_len; i++)
    series[i] = (char)tolower((unsigned char)seg[i]);
  series[code_len] = 0;
  size_t cs = p + 4;
  size_t cl = lim > cs ? lim - cs : 0;
  while (cl && (seg[cs] == ' ' || seg[cs] == '\t')) { cs++; cl--; }
  while (cl && (seg[cs + cl - 1] == ' ' || seg[cs + cl - 1] == '\t')) cl--;
  if (cl >= comp_n) cl = comp_n - 1;
  memcpy(component, seg + cs, cl);
  component[cl] = 0;
  *year_out = year;
  return 1;
}

static int tenbou_add_link(tenbou_link **arr, size_t *n, size_t *cap,
                           tenbou_link *lnk) {
  for (size_t i = 0; i < *n; i++)
    if (!strcmp((*arr)[i].url, lnk->url)) return 0;
  if (*n == *cap) {
    size_t nc = *cap ? *cap * 2 : 32;
    tenbou_link *na = realloc(*arr, nc * sizeof *na);
    if (!na) return -1;
    *arr = na;
    *cap = nc;
  }
  (*arr)[(*n)++] = *lnk;
  return 1;
}

static char *decode_tenbou_text(const char *raw, size_t len, size_t *out_len) {
  const unsigned char *u = (const unsigned char *)raw;
  if (len >= 3 && u[0] == 0xEF && u[1] == 0xBB && u[2] == 0xBF) {
    raw += 3;
    len -= 3;
  }
  if (csv_is_utf8(raw, len)) {
    char *t = nies_strndup(raw, len);
    if (!t) return NULL;
    *out_len = len;
    return t;
  }
  char *t = csv_decode_charset(raw, len, "CP932");
  if (!t) return NULL;
  *out_len = strlen(t);
  return t;
}

static int emit_tenbou_row(intel_sink *sink, const tenbou_link *lnk,
                           const char *member_full, const char *member_base,
                           const cJSON *row, int row_index) {
  char key[768], title[1024], tags[192];
  snprintf(key, sizeof key, "%.31s|%d|%.511s|%d",
           lnk->series, lnk->year, member_base, row_index);
  snprintf(title, sizeof title, "NIES GIS+ %.31s %d %.511s row %d",
           tenbou_series_label(lnk->series), lnk->year, member_base, row_index);
  snprintf(tags, sizeof tags,
           "[\"environment\",\"japan\",\"nies\",\"gisplus\",\"%.31s\"]",
           lnk->series);

  cJSON *p = cJSON_CreateObject();
  if (!p) return -1;
  cJSON_AddStringToObject(p, "series", lnk->series);
  cJSON_AddStringToObject(p, "series_name", tenbou_series_label(lnk->series));
  cJSON_AddNumberToObject(p, "year", lnk->year);
  if (lnk->component[0]) cJSON_AddStringToObject(p, "component", lnk->component);
  cJSON_AddStringToObject(p, "archive_url", lnk->url);
  cJSON_AddStringToObject(p, "member", member_base);
  cJSON_AddStringToObject(p, "member_path", member_full);
  cJSON_AddNumberToObject(p, "row_index", row_index);
  add_cells(p, row);
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);

  intel_item it = {0};
  it.remote_key      = key;
  it.title           = title;
  it.summary         = title;
  it.link            = lnk->url;
  it.lang            = "ja";
  it.record_type     = "nies-gisplus-row";
  it.properties_json = pj ? pj : "{}";
  it.tags_json       = tags;
  int rc = sink->emit(sink, &it);
  free(pj);
  return rc;
}

/* Stream one decoded member record by record; records include headers and
 * other non-empty rows. row_index is the 0-based parsed record index,
 * including any empty records that are skipped. */
static long emit_tenbou_member(intel_sink *sink, const tenbou_link *lnk,
                               const char *member_full, const char *member_base,
                               char *text, size_t len, int *err) {
  long emitted = 0;
  size_t pos = 0;
  int row_index = 0;
  while (pos < len) {
    size_t end = csv_record_end(text, len, pos, ',');
    if (end <= pos) { *err = 1; return -1; }
    int cut = end < len;
    char saved = 0;
    if (cut) { saved = text[end]; text[end] = 0; }
    cJSON *rows = csv_parse(text + pos, 0);
    if (cut) text[end] = saved;
    if (!rows) { *err = 1; return -1; }
    cJSON *row = NULL;
    cJSON_ArrayForEach(row, rows) {
      if (!row_is_empty(row)) {
        if (emit_tenbou_row(sink, lnk, member_full, member_base, row,
                            row_index) >= 0)
          emitted++;
      }
      row_index++;
    }
    cJSON_Delete(rows);
    pos = end;
  }
  return emitted;
}

static long process_tenbou_archive(const source_ctx *ctx, intel_sink *sink,
                                   jo_failset *fs, const tenbou_link *lnk) {
  http_response r = {0};
  int rc = http_request(ctx->http, "GET", lnk->url, NULL, NULL, 0,
                        NIES_ARCHIVE_TIMEOUT_MS, 1, &r);
  if (rc != 0 || r.status < 200 || r.status >= 300 || !r.body ||
      r.body_len < 4) {
    jo_failset_note(fs, lnk->url, 0, r.status, NULL);
    http_response_free(&r);
    return 0;
  }
  zip_iter it;
  if (zip_iter_open(&it, r.body, r.body_len) != 0) {
    jo_failset_note(fs, lnk->url, 0, r.status,
                    "downloaded body is not a readable ZIP archive");
    http_response_free(&r);
    return 0;
  }

  long rows = 0;
  int members_read = 0;
  char mname[512];
  for (;;) {
    char *data = NULL;
    size_t dn = 0;
    int zrc = zip_iter_next(&it, mname, sizeof mname, &data, &dn);
    if (zrc == 0) break;
    if (zrc < 0) {
      char why[256];
      snprintf(why, sizeof why, "ZIP member %.150s could not be extracted", mname);
      jo_failset_note(fs, lnk->url, 0, r.status, why);
      continue;
    }
    if (!data) continue;
    size_t nlen = strlen(mname);
    if (nlen == 0 || mname[nlen - 1] == '/' || dn == 0) { free(data); continue; }
    const char *mbase = mname;
    for (const char *q = mname; *q; q++)
      if (*q == '/') mbase = q + 1;
    if (!*mbase) { free(data); continue; }

    size_t tlen = 0;
    char *text = decode_tenbou_text(data, dn, &tlen);
    free(data);
    if (!text) {
      char why[256];
      snprintf(why, sizeof why, "ZIP member %.150s could not be decoded", mbase);
      jo_failset_note(fs, lnk->url, 0, r.status, why);
      continue;
    }
    int err = 0;
    long got = emit_tenbou_member(sink, lnk, mname, mbase, text, tlen, &err);
    free(text);
    if (err) {
      char why[256];
      snprintf(why, sizeof why, "ZIP member %.150s could not be parsed", mbase);
      jo_failset_note(fs, lnk->url, 0, r.status, why);
      continue;
    }
    members_read++;
    rows += got;
  }
  if (it.walked < it.declared) {
    char why[192];
    snprintf(why, sizeof why,
             "ZIP directory walk reached %llu of %llu declared members",
             (unsigned long long)it.walked, (unsigned long long)it.declared);
    jo_failset_note(fs, lnk->url, 0, r.status, why);
  }
  if (it.declared == 0)
    jo_failset_note(fs, lnk->url, 0, r.status,
                    "ZIP archive declares no members");
  fprintf(stderr, "[nies-tenbou-gisplus] %s %d: %d members, %ld rows\n",
          lnk->series, lnk->year, members_read, rows);
  http_response_free(&r);
  return rows;
}

static int run_tenbou(const source_ctx *ctx, intel_sink *sink) {
  jo_failset fs;
  jo_failset_init(&fs);

  http_response r = {0};
  int rc = http_request(ctx->http, "GET", TENBOU_INDEX_URL, NULL, NULL, 0,
                        NIES_PAGE_TIMEOUT_MS, 1, &r);
  if (rc != 0 || r.status < 200 || r.status >= 300 || !r.body) {
    jo_failset_note(&fs, TENBOU_INDEX_URL, 0, r.status, NULL);
    http_response_free(&r);
    jo_failset_flush(&fs, sink, ctx->source_id, "GIS+ download index", 0);
    return -1;
  }

  tenbou_link *links = NULL;
  size_t nlinks = 0, cap = 0;
  html_anchor a;
  const char *cursor = r.body;
  while ((cursor = html_anchor_next(cursor, &a)) != NULL) {
    char *url = nies_resolve_url(TENBOU_INDEX_URL, a.href, a.href_len);
    if (!url) continue;
    tenbou_link lnk;
    memset(&lnk, 0, sizeof lnk);
    if (!tenbou_parse_link(url, lnk.series, sizeof lnk.series, &lnk.year,
                           lnk.component, sizeof lnk.component)) {
      free(url);
      continue;
    }
    lnk.url = url;
    int add = tenbou_add_link(&links, &nlinks, &cap, &lnk);
    if (add <= 0) free(url);
  }
  http_response_free(&r);

  if (nlinks == 0) {
    jo_failset_note(&fs, TENBOU_INDEX_URL, 0, 200,
                    "download page listed no GIS+ yearly ZIP links");
    jo_failset_flush(&fs, sink, ctx->source_id, "GIS+ download index", 0);
    return -1;
  }

  long total = 0;
  int selected = 0;
  for (size_t i = 0; i < nlinks; i++) {
    int seen = 0;
    for (size_t j = 0; j < i; j++)
      if (!strcmp(links[j].series, links[i].series)) { seen = 1; break; }
    if (seen) continue;
    int maxy = links[i].year;
    for (size_t j = i + 1; j < nlinks; j++)
      if (!strcmp(links[j].series, links[i].series) && links[j].year > maxy)
        maxy = links[j].year;
    for (size_t j = 0; j < nlinks; j++) {
      if (strcmp(links[j].series, links[i].series) != 0 ||
          links[j].year != maxy) continue;
      selected++;
      total += process_tenbou_archive(ctx, sink, &fs, &links[j]);
    }
  }
  fprintf(stderr, "[nies-tenbou-gisplus] %d latest-year archives emitted %ld rows\n",
          selected, total);
  jo_failset_flush(&fs, sink, ctx->source_id,
                   "latest GIS+ yearly ZIP archives", total);
  int frc = jo_failset_rc(&fs, total);
  for (size_t i = 0; i < nlinks; i++) free(links[i].url);
  free(links);
  if (total == 0) return -1;
  return frc;
}

/* ─────────────────────────── GIO GHG inventory ─────────────────────────── */

typedef struct {
  char *url;
  char *base;
  int year;
  double version;
  int provisional;
} gio_link;

static int gio_parse_year(const char *base, int *year_out, const char **after_out) {
  for (const char *p = base; *p; ) {
    if (isdigit((unsigned char)*p)) {
      const char *q = p;
      while (isdigit((unsigned char)*q)) q++;
      if (q - p == 4) {
        int y = (p[0] - '0') * 1000 + (p[1] - '0') * 100 +
                (p[2] - '0') * 10 + (p[3] - '0');
        if (y >= 1900 && y <= 2100) {
          *year_out = y;
          if (after_out) *after_out = q;
          return 1;
        }
      }
      p = q;
    } else {
      p++;
    }
  }
  return 0;
}

static double gio_parse_version(const char *s) {
  const char *v = ci_find(s, "ver");
  if (v) {
    v += 3;
    while (*v == ' ' || *v == '_' || *v == '-') v++;
    if (isdigit((unsigned char)*v)) return strtod(v, NULL);
  }
  const char *g = ci_find(s, "gioweb");
  if (g) {
    g += 6;
    while (*g == ' ' || *g == '_' || *g == '-') g++;
    if (*g == 'j' || *g == 'J') g++;
    if (isdigit((unsigned char)*g)) return strtod(g, NULL);
  }
  double best = 0.0;
  for (const char *p = s; *p; p++) {
    if ((*p == '_' || *p == '-') && p[1]) {
      const char *q = p + 1;
      if (*q == 'j' || *q == 'J') q++;
      if (isdigit((unsigned char)*q)) {
        char *end = NULL;
        double d = strtod(q, &end);
        if (end != q) best = d;
      }
    }
  }
  return best;
}

static int gio_is_provisional(const char *base) {
  size_t n = strlen(base);
  return ci_contains_n(base, n, "_prov_") ||
         ci_contains_n(base, n, "provisional") ||
         ci_contains_n(base, n, "preliminary");
}

static int gio_add_link(gio_link **arr, size_t *n, size_t *cap,
                        char *url, int require_inv) {
  const char *seg;
  size_t slen;
  url_last_segment(url, &seg, &slen);
  if (!ci_ends_with(seg, slen, ".xlsx")) return 0;
  if (require_inv && !ci_contains_n(seg, slen, "gas")) return 0;
  for (size_t i = 0; i < *n; i++)
    if (!strcmp((*arr)[i].url, url)) return 0;
  char *base = nies_strndup(seg, slen);
  if (!base) return -1;
  int year = 0;
  const char *after = NULL;
  gio_parse_year(base, &year, &after);
  if (require_inv && year == 0) { free(base); return 0; }
  double ver = after ? gio_parse_version(after) : 0.0;
  int prov = require_inv ? gio_is_provisional(base) : 0;
  if (*n == *cap) {
    size_t nc = *cap ? *cap * 2 : 16;
    gio_link *na = realloc(*arr, nc * sizeof *na);
    if (!na) { free(base); return -1; }
    *arr = na;
    *cap = nc;
  }
  gio_link *e = &(*arr)[(*n)++];
  e->url = url;
  e->base = base;
  e->year = year;
  e->version = ver;
  e->provisional = prov;
  return 1;
}

static int gio_collect_links(const char *page_url, const char *html,
                             int require_inv, gio_link **out, size_t *nout) {
  *out = NULL;
  *nout = 0;
  gio_link *arr = NULL;
  size_t n = 0, cap = 0;
  html_anchor a;
  const char *cursor = html;
  while ((cursor = html_anchor_next(cursor, &a)) != NULL) {
    char *url = nies_resolve_url(page_url, a.href, a.href_len);
    if (!url) continue;
    int r = gio_add_link(&arr, &n, &cap, url, require_inv);
    if (r <= 0) free(url);
    if (r < 0) {
      for (size_t i = 0; i < n; i++) { free(arr[i].url); free(arr[i].base); }
      free(arr);
      return -1;
    }
  }
  *out = arr;
  *nout = n;
  return 0;
}

static int gio_pick_latest(gio_link *links, size_t n, int provisional,
                           const gio_link **best) {
  const gio_link *b = NULL;
  for (size_t i = 0; i < n; i++) {
    if (links[i].provisional != provisional || links[i].year == 0) continue;
    if (!b || links[i].year > b->year ||
        (links[i].year == b->year && links[i].version > b->version))
      b = &links[i];
  }
  if (!b) return 0;
  *best = b;
  return 1;
}

static int gio_latest_nid_year(const char *index_url, const char *html,
                               char **page_url_out, int *year_out) {
  html_anchor a;
  const char *cursor = html;
  char *best = NULL;
  int best_y = 0;
  while ((cursor = html_anchor_next(cursor, &a)) != NULL) {
    char *url = nies_resolve_url(index_url, a.href, a.href_len);
    if (!url) continue;
    const char *seg;
    size_t slen;
    url_last_segment(url, &seg, &slen);
    if (slen == 9 && ci_ends_with(seg, slen, ".html") && seg[4] == '.' &&
        isdigit((unsigned char)seg[0]) && isdigit((unsigned char)seg[1]) &&
        isdigit((unsigned char)seg[2]) && isdigit((unsigned char)seg[3])) {
      int y = (seg[0] - '0') * 1000 + (seg[1] - '0') * 100 +
              (seg[2] - '0') * 10 + (seg[3] - '0');
      if (y >= 1900 && y <= 2100 && y > best_y) {
        free(best);
        best = url;
        best_y = y;
        continue;
      }
    }
    free(url);
  }
  if (!best) return 0;
  *page_url_out = best;
  *year_out = best_y;
  return 1;
}

static int emit_gio_row(intel_sink *sink, const char *workbook_url,
                        const char *workbook, const char *role,
                        int edition_year, int sheet_index,
                        const char *sheet_name, int sheet_count,
                        const cJSON *row, int row_index) {
  char key[768], title[1024];
  snprintf(key, sizeof key, "%.511s|%d|%d", workbook, sheet_index, row_index);
  snprintf(title, sizeof title, "NIES GIO %.15s %.511s [%.120s] row %d",
           role, workbook, sheet_name, row_index);

  cJSON *p = cJSON_CreateObject();
  if (!p) return -1;
  cJSON_AddStringToObject(p, "workbook", workbook);
  cJSON_AddStringToObject(p, "workbook_role", role);
  cJSON_AddStringToObject(p, "workbook_url", workbook_url);
  if (edition_year > 0) cJSON_AddNumberToObject(p, "edition_year", edition_year);
  cJSON_AddNumberToObject(p, "sheet_index", sheet_index);
  cJSON_AddStringToObject(p, "sheet_name", sheet_name);
  cJSON_AddNumberToObject(p, "sheet_count", sheet_count);
  cJSON_AddNumberToObject(p, "row_index", row_index);
  add_cells(p, row);
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);

  intel_item it = {0};
  it.remote_key      = key;
  it.title           = title;
  it.summary         = title;
  it.link            = workbook_url;
  it.lang            = "ja";
  it.record_type     = "nies-gio-ghg-row";
  it.properties_json = pj ? pj : "{}";
  it.tags_json       = "[\"environment\",\"japan\",\"nies\",\"ghg-inventory\"]";
  int rc = sink->emit(sink, &it);
  free(pj);
  return rc;
}

static long emit_gio_sheet_rows(intel_sink *sink, const char *workbook_url,
                                const char *workbook, const char *role,
                                int edition_year, int sheet_index,
                                const char *sheet_name, int sheet_count,
                                const cJSON *rows) {
  long emitted = 0;
  int row_index = 0;
  for (const cJSON *row = rows ? rows->child : NULL; row;
       row = row->next, row_index++) {
    if (row_is_empty(row)) continue;
    if (emit_gio_row(sink, workbook_url, workbook, role, edition_year,
                     sheet_index, sheet_name, sheet_count, row,
                     row_index) >= 0)
      emitted++;
  }
  return emitted;
}

static long process_gio_workbook(const source_ctx *ctx, intel_sink *sink,
                                 jo_failset *fs, const char *url,
                                 const char *role, int edition_year) {
  http_response r = {0};
  int rc = http_request(ctx->http, "GET", url, NULL, NULL, 0,
                        NIES_XLSX_TIMEOUT_MS, 1, &r);
  if (rc != 0 || r.status < 200 || r.status >= 300 || !r.body ||
      r.body_len < 4) {
    jo_failset_note(fs, url, 0, r.status, NULL);
    http_response_free(&r);
    return 0;
  }
  const char *seg;
  size_t slen;
  url_last_segment(url, &seg, &slen);
  if (slen >= 512) {
    jo_failset_note(fs, url, 0, r.status, "workbook filename exceeds 511 bytes");
    http_response_free(&r);
    return 0;
  }
  char *wb = nies_strndup(seg, slen);
  if (!wb) {
    jo_failset_note(fs, url, 0, r.status, "out of memory reading workbook name");
    http_response_free(&r);
    return 0;
  }

  char err[256] = "";
  char *names = xlsx_sheet_names(r.body, r.body_len, err, sizeof err);
  if (!names || !*names) {
    char why[320];
    snprintf(why, sizeof why, "workbook could not be opened as .xlsx: %.240s",
             err[0] ? err : "no worksheets");
    jo_failset_note(fs, url, 0, r.status, why);
    free(names);
    free(wb);
    http_response_free(&r);
    return 0;
  }

  int nsheets = 1;
  for (const char *p = names; *p; p++)
    if (*p == '\n') nsheets++;

  long stored = 0;
  int sheets_ok = 0;
  int si = 0;
  const char *np = names;
  while (np) {
    const char *nl = strchr(np, '\n');
    size_t nlen = nl ? (size_t)(nl - np) : strlen(np);
    char *sname = nies_strndup(np, nlen);
    if (!sname) {
      jo_failset_note(fs, url, 0, r.status,
                      "out of memory reading worksheet name");
      break;
    }
    char *csv = NULL;
    size_t csv_len = 0;
    err[0] = 0;
    int xrc = xlsx_to_csv(r.body, r.body_len, si, NULL, &csv, &csv_len,
                          err, sizeof err);
    if (xrc != 0 || !csv) {
      char why[320];
      snprintf(why, sizeof why, "sheet %d (%.80s) conversion failed: %.160s",
               si, sname, err[0] ? err : "unknown error");
      jo_failset_note(fs, url, 0, r.status, why);
    } else {
      cJSON *rows = csv_parse(csv, 0);
      if (!rows) {
        char why[256];
        snprintf(why, sizeof why, "sheet %d (%.80s) CSV parse failed",
                 si, sname);
        jo_failset_note(fs, url, 0, r.status, why);
      } else {
        long got = emit_gio_sheet_rows(sink, url, wb, role, edition_year,
                                       si, sname, nsheets, rows);
        stored += got;
        sheets_ok++;
        cJSON_Delete(rows);
      }
      free(csv);
    }
    free(sname);
    si++;
    np = nl ? nl + 1 : NULL;
  }
  fprintf(stderr,
          "[nies-gio-ghg-inventory] %s %s: %d/%d sheets, %ld rows\n",
          role, wb, sheets_ok, nsheets, stored);
  free(names);
  free(wb);
  http_response_free(&r);
  return stored;
}

static int run_gio(const source_ctx *ctx, intel_sink *sink) {
  jo_failset fs;
  jo_failset_init(&fs);
  long total = 0;

  /* Latest confirmed and latest provisional GHG emissions workbooks. */
  http_response r = {0};
  int rc = http_request(ctx->http, "GET", GIO_GHG_INDEX_URL, NULL, NULL, 0,
                        NIES_PAGE_TIMEOUT_MS, 1, &r);
  if (rc != 0 || r.status < 200 || r.status >= 300 || !r.body) {
    jo_failset_note(&fs, GIO_GHG_INDEX_URL, 0, r.status, NULL);
  } else {
    gio_link *links = NULL;
    size_t n = 0;
    int cr = gio_collect_links(GIO_GHG_INDEX_URL, r.body, 1, &links, &n);
    if (cr < 0) {
      jo_failset_note(&fs, GIO_GHG_INDEX_URL, 0, r.status,
                      "out of memory scanning workbook links");
    } else if (n == 0) {
      jo_failset_note(&fs, GIO_GHG_INDEX_URL, 0, r.status,
                      "no greenhouse-gas .xlsx workbook links found");
    } else {
      const gio_link *conf = NULL, *prov = NULL;
      int hc = gio_pick_latest(links, n, 0, &conf);
      int hp = gio_pick_latest(links, n, 1, &prov);
      if (!hc)
        jo_failset_note(&fs, GIO_GHG_INDEX_URL, 0, r.status,
                        "no confirmed greenhouse-gas workbook link found");
      if (!hp)
        jo_failset_note(&fs, GIO_GHG_INDEX_URL, 0, r.status,
                        "no provisional greenhouse-gas workbook link found");
      if (hc)
        total += process_gio_workbook(ctx, sink, &fs, conf->url,
                                      "confirmed", conf->year);
      if (hp)
        total += process_gio_workbook(ctx, sink, &fs, prov->url,
                                      "provisional", prov->year);
    }
    for (size_t i = 0; i < n; i++) {
      free(links[i].url);
      free(links[i].base);
    }
    free(links);
  }
  http_response_free(&r);

  /* Newest National Inventory Document (NID) year's chapter workbooks. */
  r = (http_response){0};
  rc = http_request(ctx->http, "GET", GIO_NID_INDEX_URL, NULL, NULL, 0,
                    NIES_PAGE_TIMEOUT_MS, 1, &r);
  if (rc != 0 || r.status < 200 || r.status >= 300 || !r.body) {
    jo_failset_note(&fs, GIO_NID_INDEX_URL, 0, r.status, NULL);
  } else {
    char *year_url = NULL;
    int year = 0;
    if (!gio_latest_nid_year(GIO_NID_INDEX_URL, r.body, &year_url, &year)) {
      jo_failset_note(&fs, GIO_NID_INDEX_URL, 0, r.status,
                      "NID index listed no year pages");
    } else {
      http_response yr = {0};
      int yrc = http_request(ctx->http, "GET", year_url, NULL, NULL, 0,
                             NIES_PAGE_TIMEOUT_MS, 1, &yr);
      if (yrc != 0 || yr.status < 200 || yr.status >= 300 || !yr.body) {
        jo_failset_note(&fs, year_url, 0, yr.status, NULL);
      } else {
        gio_link *nlinks = NULL;
        size_t nn = 0;
        int ncr = gio_collect_links(year_url, yr.body, 0, &nlinks, &nn);
        if (ncr < 0) {
          jo_failset_note(&fs, year_url, 0, yr.status,
                          "out of memory scanning NID workbook links");
        } else if (nn == 0) {
          jo_failset_note(&fs, year_url, 0, yr.status,
                          "NID year page listed no .xlsx workbooks");
        } else {
          for (size_t i = 0; i < nn; i++) {
            int ey = nlinks[i].year > 0 ? nlinks[i].year : year;
            total += process_gio_workbook(ctx, sink, &fs, nlinks[i].url,
                                          "nid", ey);
          }
        }
        for (size_t i = 0; i < nn; i++) {
          free(nlinks[i].url);
          free(nlinks[i].base);
        }
        free(nlinks);
      }
      http_response_free(&yr);
      free(year_url);
    }
  }
  http_response_free(&r);

  fprintf(stderr, "[nies-gio-ghg-inventory] emitted %ld rows\n", total);
  jo_failset_flush(&fs, sink, ctx->source_id,
                   "latest GIO GHG workbooks", total);
  int frc = jo_failset_rc(&fs, total);
  if (total == 0) return -1;
  return frc;
}

/* ───────────────────────────── registrations ───────────────────────────── */

static const source_def nies_tenbou_gisplus_def = {
  .id = "nies-tenbou-gisplus",
  .collector = "environment",
  .name = "NIES 環境展望台 GIS+ latest yearly environmental GIS archives",
  .name_ja = "環境展望台 GIS+ 最新年度環境GISデータ",
  .update_interval_sec = 604800,
  .run = run_tenbou,
  .category = "environment",
  .type = "dataset",
  .url = TENBOU_INDEX_URL,
  .description =
    "Newest available yearly ZIP archive per NIES 環境展望台 GIS+ series — "
    "acid rain (ar), hazardous air pollutants (ha), dioxins (dx), traffic "
    "noise (tn), marine (me; all newest-year components such as summer/fall), "
    "heatstroke (hs) — resolved live from the GIS+ download page. Every ZIP "
    "member is read (CP932 or UTF-8 as appropriate), and every non-empty row "
    "is emitted with all raw cells, including headers and multi-row headers. "
    "Scope is bounded to the latest yearly archive per series, not the full "
    "historical series of archives.",
  .free_tier = 1,
};
REGISTER_SOURCE(nies_tenbou_gisplus_def)

static const source_def nies_gio_ghg_inventory_def = {
  .id = "nies-gio-ghg-inventory",
  .collector = "environment",
  .name = "NIES Greenhouse Gas Inventory Office latest workbooks",
  .name_ja = "国立環境研究所 温室効果ガスインベントリ 最新ワークブック",
  .update_interval_sec = 604800,
  .run = run_gio,
  .category = "environment",
  .type = "dataset",
  .url = GIO_GHG_INDEX_URL,
  .description =
    "Latest NIES Greenhouse Gas Inventory Office workbooks: the newest "
    "confirmed and newest provisional L5-7gas GIOweb editions resolved from "
    "the ghgdata archive index, plus the newest NID year's chapter workbooks "
    "from the nirdata archive. Every worksheet of every selected workbook is "
    "converted and every non-empty row is emitted with all raw cells, "
    "preserving multi-row headers. Scope is bounded to those latest editions, "
    "not every historical workbook on the archive pages.",
  .free_tier = 1,
};
REGISTER_SOURCE(nies_gio_ghg_inventory_def)
