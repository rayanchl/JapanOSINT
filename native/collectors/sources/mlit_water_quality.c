/* collectors/sources/mlit_water_quality.c
 *
 * Source: mlit-river-water-quality — MLIT 水文水質データベース (water-inf-app)
 * water-quality observations, WQ02 水質一覧 (viewType 02 = 生活環境の環境基準
 * 項目), for ONE river station id supplied as ctx->entity.
 *
 * The entity is the station's numeric 観測所記号 (e.g. 401011281104050 for 中川,
 * 401011281104007 for 岩尾内ダム). Measured 2026-12-24: the water-quality
 * station register (comsite.json?komoku_code=03&simple, 2,463 stations) has
 * numeric ids of 6/13/14/15 digits, so any non-empty run of digits is accepted
 * (whitespace around it is trimmed).
 *
 * THE FLOW (measured live 2026-12-24, 401011281104050):
 *   1. GET  /water-inf-app/api/token/csrf
 *            -> 200 JSON {"csrftoken":"..."} + Set-Cookie: csrftoken=...
 *               (the body token is masked and differs from the cookie value)
 *   2. POST /water-inf-app/download/value/wqv/02
 *            headers: X-CSRFToken: <body token>, Content-Type: application/json,
 *                     Origin: https://www1.river.go.jp, Referer: <download page>
 *            body:   {"from":"YYYY-01","to":"YYYY-12","id":"<station>"}
 *            -> 202 JSON {"task_id":"...","message":"..."}
 *   3. GET  /water-inf-app/download/value/progress?task_id=<id>
 *            -> 202 while pending, 200 JSON with filename/http_status when done
 *   4. GET  /water-inf-app/download/value/receive?task_id=<id>
 *            -> 200 application/zip
 *
 * Every request needs `Sec-Fetch-Mode: cors` (without it nginx answers 403
 * HTML). The cookie jar is the engine's per-run session client
 * (http_client_new_session): the token response's Set-Cookie is replayed on the
 * POST and later calls, while the body token travels in X-CSRFToken. A POST
 * sent without the cookie is 403; the server also answered an intermittent 503
 * on a valid flow (about 1 in 3 probes), and 503 again for a wrong token, so
 * the POST is retried with http_request's bounded 5xx backoff.
 *
 * The server's from/to is a YEAR window: 2024-01..2024-01 returned the whole
 * 2024.csv, and a multi-year range produced one inner zip per year. It can
 * also return more years than requested, so the collector emits EVERY CSV
 * member and EVERY data row returned — it never filters by the requested year
 * and titles each row from the CSV's own year/date, never claiming a narrower
 * window than the archive served.
 *
 * Archive shape measured: outer zip holds
 *   401011281104050/wqv/02/2024.zip   (inner zip)
 *   凡例.txt                          (legend; documented non-data member)
 * and the inner zip holds 2024.csv (CP932, 32 header columns, 12 monthly data
 * rows, 2,372 bytes). Both levels are walked with zip_iter; every inner CSV is
 * decoded with csv_decode_charset(..., "CP932") and parsed with csv_parse.
 *
 * Emitted rows: one intel item per data row, remote_key
 * "<station>|<year>|<rowIndex>" (rowIndex is the 0-based row index in the
 * parsed CSV, header = row 0). properties_json carries station, year, archive,
 * filename, inner_filename, response_filename, row_index, datetime, position,
 * columns (the complete header row) and cells (every cell of the row).
 *
 * robots.txt note: https://www1.river.go.jp/robots.txt disallows
 * /water-inf-app/ (and /search/) with Crawl-delay: 3600. This collector
 * implements the station-download flow explicitly requested by the owner; it
 * is an on-demand entity pivot (interval 0), one station/year per request with
 * bounded polling, not a crawl. */
#include "source.h"
#include "lib/jocore.h"
#include "lib/csv.h"
#include "lib/zipread.h"
#include "third_party/cJSON.h"
#include "_timefmt.inc"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define MLIT_SOURCE_ID   "mlit-river-water-quality"
#define MLIT_DOWNLOAD_PAGE "https://www1.river.go.jp/search/download"
#define MLIT_TOKEN_URL   "https://www1.river.go.jp/water-inf-app/api/token/csrf"
#define MLIT_POST_URL    "https://www1.river.go.jp/water-inf-app/download/value/wqv/02"
#define MLIT_PROGRESS_PREFIX \
  "https://www1.river.go.jp/water-inf-app/download/value/progress?task_id="
#define MLIT_RECEIVE_PREFIX \
  "https://www1.river.go.jp/water-inf-app/download/value/receive?task_id="

/* No per-row User-Agent: www1.river.go.jp answers the engine's JO_USER_AGENT
 * (measured 2026-12-24 on the token endpoint), and every agent decision stays
 * in core/host_agents.def. Only Sec-Fetch-Mode: cors is required by the edge. */
#define MLIT_TIMEOUT_MS      30000
#define MLIT_POLL_TRIES      30
#define MLIT_POLL_SLEEP_MS   1000
#define MLIT_ZIP_DEPTH_TRIES 6

static const char *const MLIT_HDR_JSON[] = {
  "Referer: " MLIT_DOWNLOAD_PAGE,
  "Sec-Fetch-Mode: cors",
  "Accept: application/json, text/plain, */*",
  NULL
};

static const char *const MLIT_HDR_RECEIVE[] = {
  "Referer: " MLIT_DOWNLOAD_PAGE,
  "Sec-Fetch-Mode: cors",
  "Accept: */*",
  NULL
};

/* ── small helpers ──────────────────────────────────────────────────────── */

/* Trim ASCII blanks around a station id and require digits only. Returns 1
 * with the id in `out`. Measured station ids are numeric (6..15 digits). */
static int normalize_station(const char *entity, char *out, size_t cap) {
  if (!entity || cap == 0) return 0;
  while (*entity == ' ' || *entity == '\t' || *entity == '\r' || *entity == '\n')
    entity++;
  size_t n = strlen(entity);
  while (n && (entity[n - 1] == ' ' || entity[n - 1] == '\t' ||
               entity[n - 1] == '\r' || entity[n - 1] == '\n'))
    n--;
  if (n == 0 || n >= cap) return 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)entity[i];
    if (c < '0' || c > '9') return 0;
  }
  memcpy(out, entity, n);
  out[n] = 0;
  return 1;
}

/* Sleep in short slices so a cancelled run does not hang in the poll loop.
 * Returns 0 when the full wait elapsed, -1 when ctx->cancel was raised. */
static int mlit_sleep(const source_ctx *ctx, int ms) {
  while (ms > 0) {
    if (ctx && ctx->cancel && *ctx->cancel) return -1;
    int step = ms > 100 ? 100 : ms;
    struct timespec ts;
    ts.tv_sec = step / 1000;
    ts.tv_nsec = (long)(step % 1000) * 1000000L;
    nanosleep(&ts, NULL);
    ms -= step;
  }
  return (ctx && ctx->cancel && *ctx->cancel) ? -1 : 0;
}

static const char *base_name(const char *path) {
  if (!path) return "";
  const char *s = strrchr(path, '/');
  return s ? s + 1 : path;
}

static int has_suffix_ci(const char *s, const char *suf) {
  if (!s || !suf) return 0;
  size_t n = strlen(s), m = strlen(suf);
  if (n < m) return 0;
  return strcasecmp(s + n - m, suf) == 0;
}

/* "2024.csv" / "…/2024.zip" -> 2024; 0 when the basename is not a year file. */
static int year_from_name(const char *path) {
  const char *b = base_name(path);
  if (strlen(b) < 5) return 0;
  for (int i = 0; i < 4; i++)
    if (b[i] < '0' || b[i] > '9') return 0;
  if (b[4] != '.') return 0;
  int y = (b[0] - '0') * 1000 + (b[1] - '0') * 100 +
          (b[2] - '0') * 10 + (b[3] - '0');
  return (y >= 1900 && y <= 2200) ? y : 0;
}

/* "YYYY/MM/DD …" or "YYYY-MM-DD …" (also used to tell a data row from a
 * header row: the measured header starts with 日時, the data with 2024/01/10). */
static int looks_like_date_cell(const char *s) {
  if (!s || strlen(s) < 5) return 0;
  for (int i = 0; i < 4; i++)
    if (s[i] < '0' || s[i] > '9') return 0;
  return s[4] == '/' || s[4] == '-';
}

static int year_from_date_cell(const char *s) {
  if (!looks_like_date_cell(s)) return 0;
  int y = (s[0] - '0') * 1000 + (s[1] - '0') * 100 +
          (s[2] - '0') * 10 + (s[3] - '0');
  return (y >= 1900 && y <= 2200) ? y : 0;
}

static const char *cell_at(const cJSON *row, int idx) {
  const cJSON *c = cJSON_GetArrayItem(row, idx);
  return (c && cJSON_IsString(c) && c->valuestring) ? c->valuestring : "";
}

static int row_is_blank(const cJSON *row) {
  int n = cJSON_GetArraySize(row);
  for (int i = 0; i < n; i++) {
    const char *s = cell_at(row, i);
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    if (*s) return 0;
  }
  return 1;
}

/* ZIP member names without the UTF-8 flag are CP932 on Japanese archives. */
static char *name_utf8(const char *name) {
  if (!name) return NULL;
  size_t n = strlen(name);
  if (csv_is_utf8(name, n)) {
    char *d = malloc(n + 1);
    if (d) memcpy(d, name, n + 1);
    return d;
  }
  return csv_decode_charset(name, n, "CP932");
}

static char *join_url(const char *prefix, const char *suffix) {
  if (!prefix || !suffix) return NULL;
  size_t a = strlen(prefix), b = strlen(suffix);
  char *u = malloc(a + b + 1);
  if (!u) return NULL;
  memcpy(u, prefix, a);
  memcpy(u + a, suffix, b + 1);
  return u;
}

static int json_http_status(const cJSON *o) {
  const cJSON *v = cJSON_GetObjectItem(o, "http_status");
  if (!v) return 200;                         /* not stated -> success */
  if (cJSON_IsNumber(v)) return (int)v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring) {
    char *end = NULL;
    long x = strtol(v->valuestring, &end, 10);
    if (end != v->valuestring) return (int)x;
  }
  return 0;
}

/* ── walk state ─────────────────────────────────────────────────────────── */

typedef struct {
  intel_sink *sink;
  const char *source_id;
  char station[64];
  char response_filename[256];
  int requested_year;
  long emitted;
  long emit_errors;
  int csv_members;
  int zip_members;
  int failed_members;
  cJSON *failed_list;            /* [{member, reason}] — owned */
} mlit_walk;

static void note_failed_member(mlit_walk *w, const char *member,
                               const char *why) {
  w->failed_members++;
  fprintf(stderr, "[%s] unreadable archive member %s: %s\n",
          w->source_id, (member && *member) ? member : "(unnamed)",
          why ? why : "error");
  if (!w->failed_list) w->failed_list = cJSON_CreateArray();
  if (!w->failed_list) return;
  cJSON *e = cJSON_CreateObject();
  if (!e) return;
  char *u = name_utf8(member ? member : "");
  cJSON_AddStringToObject(e, "member", u ? u : "");
  free(u);
  cJSON_AddStringToObject(e, "reason", why ? why : "error");
  cJSON_AddItemToArray(w->failed_list, e);
}

/* ── CSV member -> intel rows ───────────────────────────────────────────── */

static void emit_csv_member(mlit_walk *w, const char *csv_member,
                            const char *archive_member, const char *raw,
                            size_t raw_len) {
  char *text = csv_decode_charset(raw, raw_len, "CP932");
  if (!text) {
    note_failed_member(w, csv_member, "CP932 decode failed");
    return;
  }
  cJSON *rows = csv_parse(text, 0);
  free(text);
  int repairs = csv_quote_repairs();
  if (!rows || !cJSON_IsArray(rows)) {
    cJSON_Delete(rows);
    note_failed_member(w, csv_member, "CSV parse failed");
    return;
  }
  int nrows = cJSON_GetArraySize(rows);
  if (nrows <= 0) {
    fprintf(stderr, "[%s] CSV member %s is empty\n", w->source_id, csv_member);
    cJSON_Delete(rows);
    return;
  }

  const cJSON *first = rows->child;           /* row 0, not a first-only read:
                                               * every later row is walked below */
  int has_header = !(first && looks_like_date_cell(cell_at(first, 0)));
  int data_start = has_header ? 1 : 0;
  cJSON *columns = (has_header && first) ? cJSON_Duplicate(first, 1) : NULL;
  if (!columns) columns = cJSON_CreateArray();
  if (!columns) {
    cJSON_Delete(rows);
    note_failed_member(w, csv_member, "out of memory");
    return;
  }

  char *csv_u8 = name_utf8(csv_member);
  char *arc_u8 = name_utf8(archive_member);
  const char *base = base_name(csv_member);
  char *base_u8 = name_utf8(base);
  const char *base_s = base_u8 ? base_u8 : base;
  int csv_year = year_from_name(csv_member);
  if (!csv_year) csv_year = year_from_name(archive_member);

  long rows_here = 0;
  for (int i = data_start; i < nrows; i++) {
    cJSON *row = cJSON_GetArrayItem(rows, i);
    if (!row || !cJSON_IsArray(row)) continue;
    if (row_is_blank(row)) continue;

    int ncells = cJSON_GetArraySize(row);
    const char *dt = cell_at(row, 0);
    const char *loc = cell_at(row, 1);
    int year = csv_year ? csv_year : year_from_date_cell(dt);

    char key[160], title[512], summary[1024];
    jo_snprintf_utf8(key, sizeof key, "%s|%d|%d", w->station, year, i);
    jo_snprintf_utf8(title, sizeof title, "MLIT water quality %s — %s",
                     w->station, dt);
    jo_snprintf_utf8(summary, sizeof summary,
      "水文水質データベース WQ02 station %s, year %d, row %d — %s%s%s (%d cells, %s)",
      w->station, year, i, dt, loc[0] ? " / " : "", loc[0] ? loc : "",
      ncells, base_s);

    cJSON *p = cJSON_CreateObject();
    if (!p) { w->emit_errors++; continue; }
    cJSON_AddStringToObject(p, "station", w->station);
    cJSON_AddNumberToObject(p, "year", year);
    cJSON_AddStringToObject(p, "archive",
                            arc_u8 ? arc_u8 : archive_member);
    cJSON_AddStringToObject(p, "filename", csv_u8 ? csv_u8 : csv_member);
    cJSON_AddStringToObject(p, "inner_filename", base_s);
    if (w->response_filename[0])
      cJSON_AddStringToObject(p, "response_filename", w->response_filename);
    cJSON_AddNumberToObject(p, "row_index", i);
    cJSON_AddStringToObject(p, "datetime", dt);
    cJSON_AddStringToObject(p, "position", loc);
    if (repairs > 0) cJSON_AddNumberToObject(p, "csv_quote_repairs", repairs);
    cJSON *colcopy = cJSON_Duplicate(columns, 1);
    cJSON *cellcopy = cJSON_Duplicate(row, 1);
    if (!colcopy || !cellcopy) {
      cJSON_Delete(colcopy);
      cJSON_Delete(cellcopy);
      cJSON_Delete(p);
      w->emit_errors++;
      continue;
    }
    cJSON_AddItemToObject(p, "columns", colcopy);
    cJSON_AddItemToObject(p, "cells", cellcopy);
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    if (!pj) { w->emit_errors++; continue; }

    intel_item it = {0};
    it.remote_key      = key;
    it.title           = title;
    it.summary         = summary;
    it.link            = MLIT_DOWNLOAD_PAGE;
    it.lang            = "ja";
    it.record_type     = "water-quality-observation";
    it.properties_json = pj;
    it.tags_json       = "[\"japan\",\"mlit\",\"water-quality\",\"river\","
                         "\"environment\"]";
    if (w->sink && w->sink->emit && w->sink->emit(w->sink, &it) >= 0) {
      w->emitted++;
      rows_here++;
    } else {
      w->emit_errors++;
    }
    free(pj);
  }
  fprintf(stderr, "[%s] %s: %ld row(s), %d column(s)%s\n",
          w->source_id, csv_member, rows_here,
          cJSON_GetArraySize(columns),
          repairs > 0 ? " (quote repairs applied)" : "");
  free(csv_u8);
  free(arc_u8);
  free(base_u8);
  cJSON_Delete(columns);
  cJSON_Delete(rows);
}

/* ── recursive ZIP walk (outer zip -> inner year zips -> CSVs) ──────────── */

static int process_zip(const char *buf, size_t len, const char *archive_path,
                       int depth, mlit_walk *w) {
  if (depth > MLIT_ZIP_DEPTH_TRIES) {
    note_failed_member(w, archive_path,
                       "ZIP nesting deeper than the reader's bound");
    return -1;
  }
  zip_iter it;
  if (zip_iter_open(&it, buf, len) != 0) {
    if (depth == 0)
      fprintf(stderr, "[%s] response body is not a readable ZIP archive\n",
              w->source_id);
    else
      note_failed_member(w, archive_path, "not a readable ZIP archive");
    return -1;
  }

  char name[1024];
  char *data = NULL;
  size_t n = 0;
  int zrc;
  while ((zrc = zip_iter_next(&it, name, sizeof name, &data, &n)) != 0) {
    if (zrc < 0 || !data) {
      note_failed_member(w, name, "member could not be inflated or read");
      free(data);
      data = NULL;
      continue;
    }
    if (!name[0] || name[strlen(name) - 1] == '/') { free(data); data = NULL; continue; }
    if (has_suffix_ci(name, ".zip")) {
      w->zip_members++;
      process_zip(data, n, name, depth + 1, w);
    } else if (has_suffix_ci(name, ".csv")) {
      w->csv_members++;
      emit_csv_member(w, name, archive_path, data, n);
    } else {
      /* 凡例.txt is the legend/documentation member measured beside the year
       * zip; it carries no observation row. Logged rather than silently
       * treated as data. */
      fprintf(stderr, "[%s] archive member %s is not CSV/ZIP; skipped as "
                      "documentation\n", w->source_id, name);
    }
    free(data);
    data = NULL;
  }
  if (it.declared > it.walked) {
    char why[256];
    unsigned long long missing = it.declared - it.walked;
    jo_snprintf_utf8(why, sizeof why,
      "%llu member(s) declared in the ZIP directory were not reachable",
      missing);
    note_failed_member(w, archive_path, why);
  }
  return 0;
}

/* ── the CSRF / async task flow ─────────────────────────────────────────── */

static int run_flow(const source_ctx *ctx, intel_sink *sink, http_client *sc,
                    const char *sid, const char *station, int requested_year,
                    const char *from_s, const char *to_s) {
  if (ctx->cancel && *ctx->cancel) {
    fprintf(stderr, "[%s] cancelled before start\n", sid);
    return -1;
  }

  /* 1. CSRF token. The session client's cookie jar keeps the Set-Cookie
   *    csrftoken; the body value goes in X-CSRFToken (they differ). */
  http_response tr = {0};
  int hrc = http_request(sc, "GET", MLIT_TOKEN_URL, MLIT_HDR_JSON, NULL, 0,
                         MLIT_TIMEOUT_MS, 2, &tr);
  if (hrc != 0 || tr.status != 200 || !tr.body || tr.body_len == 0) {
    fprintf(stderr, "[%s] CSRF token request failed (transport=%d, status %ld, "
                    "bytes %zu)\n", sid, hrc, tr.status, tr.body_len);
    http_response_free(&tr);
    return -1;
  }
  cJSON *tj = cJSON_Parse(tr.body);
  http_response_free(&tr);
  if (!tj) {
    fprintf(stderr, "[%s] CSRF token response is not JSON\n", sid);
    return -1;
  }
  char *csrf_hdr = NULL;
  {
    const char *tok = jo_sv(tj, "csrftoken");
    if (tok && *tok) {
      size_t tl = strlen(tok);
      size_t pre = sizeof "X-CSRFToken: " - 1;
      if (tl <= 4096) {
        csrf_hdr = malloc(pre + tl + 1);
        if (csrf_hdr) {
          memcpy(csrf_hdr, "X-CSRFToken: ", pre);
          memcpy(csrf_hdr + pre, tok, tl + 1);
        }
      }
    }
  }
  cJSON_Delete(tj);
  if (!csrf_hdr) {
    fprintf(stderr, "[%s] CSRF token response carried no usable csrftoken\n", sid);
    return -1;
  }

  /* 2. POST the download task. */
  cJSON *bodyj = cJSON_CreateObject();
  if (!bodyj) { free(csrf_hdr); return -1; }
  cJSON_AddStringToObject(bodyj, "from", from_s);
  cJSON_AddStringToObject(bodyj, "to", to_s);
  cJSON_AddStringToObject(bodyj, "id", station);
  char *body = cJSON_PrintUnformatted(bodyj);
  cJSON_Delete(bodyj);
  if (!body) { free(csrf_hdr); return -1; }

  const char *post_hdrs[] = {
    "Referer: " MLIT_DOWNLOAD_PAGE,
    "Origin: https://www1.river.go.jp",
    "Sec-Fetch-Mode: cors",
    "Accept: application/json, text/plain, */*",
    "Content-Type: application/json",
    csrf_hdr,
    NULL
  };
  http_response pr = {0};
  hrc = http_request(sc, "POST", MLIT_POST_URL, post_hdrs,
                     body, strlen(body), MLIT_TIMEOUT_MS, 3, &pr);
  free(body);
  free(csrf_hdr);
  if (hrc != 0 || pr.status < 200 || pr.status >= 300) {
    fprintf(stderr, "[%s] download task POST failed (transport=%d, status %ld)\n",
            sid, hrc, pr.status);
    http_response_free(&pr);
    return -1;
  }
  cJSON *pj = cJSON_Parse(pr.body ? pr.body : "");
  http_response_free(&pr);
  if (!pj) {
    fprintf(stderr, "[%s] download task response is not JSON\n", sid);
    return -1;
  }
  const char *task_id = jo_sv(pj, "task_id");
  char *tid_enc = (task_id && *task_id) ? jo_urlencode(task_id) : NULL;
  cJSON_Delete(pj);
  if (!tid_enc) {
    fprintf(stderr, "[%s] download task response carried no task id\n", sid);
    return -1;
  }

  /* 3. Poll progress: 202 pending, 200 done. Bounded to MLIT_POLL_TRIES. */
  char *prog_url = join_url(MLIT_PROGRESS_PREFIX, tid_enc);
  if (!prog_url) { free(tid_enc); return -1; }
  char resp_filename[256] = "";
  int done = 0;
  for (int poll = 0; poll < MLIT_POLL_TRIES; poll++) {
    if (ctx->cancel && *ctx->cancel) {
      fprintf(stderr, "[%s] cancelled while polling task progress\n", sid);
      break;
    }
    http_response gr = {0};
    hrc = http_request(sc, "GET", prog_url, MLIT_HDR_JSON, NULL, 0,
                       MLIT_TIMEOUT_MS, 0, &gr);
    if (hrc != 0) {
      fprintf(stderr, "[%s] progress poll %d/%d transport failure\n",
              sid, poll + 1, MLIT_POLL_TRIES);
      http_response_free(&gr);
      if (poll + 1 < MLIT_POLL_TRIES &&
          mlit_sleep(ctx, MLIT_POLL_SLEEP_MS) != 0) break;
      continue;
    }
    if (gr.status == 200) {
      cJSON *gj = gr.body ? cJSON_Parse(gr.body) : NULL;
      if (!gj) {
        fprintf(stderr, "[%s] progress answered 200 with a non-JSON body\n", sid);
        http_response_free(&gr);
        break;
      }
      int hs = json_http_status(gj);
      if (hs != 200) {
        fprintf(stderr, "[%s] task ended with upstream http_status %d\n", sid, hs);
        cJSON_Delete(gj);
        http_response_free(&gr);
        break;
      }
      const char *fn = jo_sv(gj, "filename");
      if (fn) jo_snprintf_utf8(resp_filename, sizeof resp_filename, "%s", fn);
      cJSON_Delete(gj);
      http_response_free(&gr);
      done = 1;
      break;
    }
    if (gr.status == 202 || gr.status == 429 ||
        (gr.status >= 500 && gr.status <= 599)) {
      if (gr.status != 202)
        fprintf(stderr, "[%s] progress poll %d/%d got status %ld; retrying\n",
                sid, poll + 1, MLIT_POLL_TRIES, gr.status);
      http_response_free(&gr);
      if (poll + 1 < MLIT_POLL_TRIES &&
          mlit_sleep(ctx, MLIT_POLL_SLEEP_MS) != 0) break;
      continue;
    }
    fprintf(stderr, "[%s] progress poll %d/%d failed (status %ld)\n",
            sid, poll + 1, MLIT_POLL_TRIES, gr.status);
    http_response_free(&gr);
    break;
  }
  free(prog_url);
  if (!done) {
    fprintf(stderr, "[%s] task did not complete (%d polls)\n", sid, MLIT_POLL_TRIES);
    free(tid_enc);
    return -1;
  }

  /* 4. Receive the generated archive. */
  char *recv_url = join_url(MLIT_RECEIVE_PREFIX, tid_enc);
  free(tid_enc);
  if (!recv_url) return -1;
  http_response zr = {0};
  hrc = http_request(sc, "GET", recv_url, MLIT_HDR_RECEIVE, NULL, 0,
                     MLIT_TIMEOUT_MS, 2, &zr);
  free(recv_url);
  if (hrc != 0 || zr.status != 200 || !zr.body || zr.body_len == 0) {
    fprintf(stderr, "[%s] archive receive failed (transport=%d, status %ld, "
                    "bytes %zu)\n", sid, hrc, zr.status, zr.body_len);
    http_response_free(&zr);
    return -1;
  }
  if (zr.body_len < 4 || zr.body[0] != 'P' || zr.body[1] != 'K') {
    fprintf(stderr, "[%s] archive receive returned a non-ZIP body (status %ld, "
                    "%zu bytes)\n", sid, zr.status, zr.body_len);
    http_response_free(&zr);
    return -1;
  }

  mlit_walk w;
  memset(&w, 0, sizeof w);
  w.sink = sink;
  w.source_id = sid;
  w.requested_year = requested_year;
  jo_snprintf_utf8(w.station, sizeof w.station, "%s", station);
  if (resp_filename[0])
    jo_snprintf_utf8(w.response_filename, sizeof w.response_filename, "%s",
                     resp_filename);
  int zrc = process_zip(zr.body, zr.body_len, resp_filename, 0, &w);
  http_response_free(&zr);
  if (zrc != 0) {
    cJSON_Delete(w.failed_list);
    return -1;
  }

  fprintf(stderr, "[%s] station %s, requested %d: emitted %ld row(s) from "
                  "%d CSV member(s) in %d ZIP(s)%s\n",
          sid, station, requested_year, w.emitted, w.csv_members, w.zip_members,
          (w.failed_members || w.emit_errors) ? " (partial: see notice)" : "");

  if (w.emitted > 0) {
    if (w.failed_members > 0 || w.emit_errors > 0) {
      cJSON *extra = cJSON_CreateObject();
      if (extra) {
        cJSON_AddStringToObject(extra, "station", station);
        cJSON_AddNumberToObject(extra, "requested_year", requested_year);
        cJSON_AddNumberToObject(extra, "csv_members_seen", w.csv_members);
        cJSON_AddNumberToObject(extra, "zip_members_seen", w.zip_members);
        cJSON_AddNumberToObject(extra, "failed_members", w.failed_members);
        if (w.emit_errors > 0)
          cJSON_AddNumberToObject(extra, "records_emit_failed",
                                  (double)w.emit_errors);
        if (w.failed_list) {
          cJSON_AddItemToObject(extra, "failed_member_details", w.failed_list);
          w.failed_list = NULL;
        }
      }
      jo_truncation_notice_ex(sink, sid, station, w.emitted, -1,
        "one or more members of the station archive could not be read, inflated "
        "or parsed; the stored rows are not everything the archive holds",
        "re-fetch the station archive and inspect failed_member_details if the "
        "upstream zip remains damaged",
        extra);
    }
    cJSON_Delete(w.failed_list);
    return 0;
  }

  cJSON_Delete(w.failed_list);
  fprintf(stderr, "[%s] station %s: no observation rows emitted%s\n",
          sid, station,
          w.failed_members ? " (archive members failed)" :
                             " (empty archive or no CSV data)");
  return -1;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *sid = (ctx && ctx->source_id && *ctx->source_id)
                      ? ctx->source_id : MLIT_SOURCE_ID;
  if (!ctx || !ctx->entity || !*ctx->entity) {
    fprintf(stderr, "[%s] missing entity: expected an MLIT river station id "
                    "(numeric 観測所記号, e.g. 401011281104050)\n", sid);
    return -1;
  }
  char station[64];
  if (!normalize_station(ctx->entity, station, sizeof station)) {
    fprintf(stderr, "[%s] entity is not a numeric MLIT station id; rejected\n",
            sid);
    return -1;
  }

  /* Default latest complete year = current JST calendar year - 1. */
  time_t jst_now = time(NULL) + 9 * 3600;
  struct tm tmv;
  int requested_year = 0;
  if (jo_tm_utc(jst_now, &tmv))
    requested_year = tmv.tm_year + 1900 - 1;
  if (requested_year < 1900 || requested_year > 2200) {
    fprintf(stderr, "[%s] cannot determine the current JST year\n", sid);
    return -1;
  }
  char from_s[16], to_s[16];
  jo_snprintf_utf8(from_s, sizeof from_s, "%04d-01", requested_year);
  jo_snprintf_utf8(to_s, sizeof to_s, "%04d-12", requested_year);

  http_client *sc = http_client_new_session();
  if (!sc) {
    fprintf(stderr, "[%s] cannot create a cookie-holding session client "
                    "(libcurl without cookie support, or out of memory)\n", sid);
    return -1;
  }
  int rc = run_flow(ctx, sink, sc, sid, station, requested_year, from_s, to_s);
  if (ctx->http) http_client_absorb(ctx->http, sc);
  http_client_free(sc);
  return rc;
}

static const source_def mlit_river_water_quality_def = {
  .id = MLIT_SOURCE_ID,
  .collector = "environment",
  .name = "MLIT River Water Quality — WQ02 observation archive",
  .name_ja = "国土交通省 水文水質データベース 水質観測値",
  .update_interval_sec = 0,
  .run = run,
  .category = "environment",
  .type = "dataset",
  .url = MLIT_DOWNLOAD_PAGE,
  .description = "国土交通省 水文水質データベース (water-inf-app) の水質一覧 "
    "WQ02 (生活環境の環境基準項目) を、観測所ID (数値の観測所記号、例 "
    "401011281104050 中川) について取得する: CSRF トークン → 非同期タスク投入 → "
    "進捗ポーリング → ZIP 受信 → 入れ子 ZIP 内の CP932 CSV を全行展開。"
    "各行の全ヘッダー列と全セルを保持する。",
  .free_tier = 1,
  .kind = SOURCE_KIND_PIVOT,
  .accepts = "text",
};
REGISTER_SOURCE(mlit_river_water_quality_def)
