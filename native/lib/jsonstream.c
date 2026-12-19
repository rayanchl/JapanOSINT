/* lib/jsonstream.c — see jsonstream.h. */
#include "jsonstream.h"
#include "joenv.h"
#include "jsonlist.h"
#include "jsonbig.h"
#include "core/hostgate.h"
#include "core/httpclient.h"   /* the one curl_global_init, UA, transport policy */
#include "core/url_override.h"
#include "third_party/cJSON.h"
#include "pagewalk.h"          /* pw_url_redact: no key in a stored URL */
#include "jocore.h"            /* HP_LOGURL: no query string in a log line */
#include "_credential_notice.inc"   /* jo_needs_credential: the gated state */
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Elements bigger than this are skipped and counted rather than truncated and
 * guessed at — the same choice lib/bigfile.c makes for over-long lines. A
 * government register record is a few KB; 4 MB means the boundary scan has lost
 * sync or the upstream shape is not what we think. */
#define JS_MAX_ELEM   (4u * 1024u * 1024u)
/* Window kept while hunting for the array start. Generous enough for a large
 * enclosing-object header, bounded so a non-array document cannot grow it. */
#define JS_MAX_PREFIX (1u * 1024u * 1024u)

typedef struct {
  intel_sink *sink;
  const char *source_id, *record_type, *lang, *tags_json;

  char  *buf;            /* rolling window                                  */
  size_t len, cap;

  int    started;        /* have we found the opening '[' of the array?     */
  int    depth;          /* brace/bracket depth INSIDE the current element  */
  int    instr, esc;     /* string state, so braces in strings do not count */
  /* How far into the current element we have ALREADY scanned. An element
   * routinely spans several network chunks, and the first version of this
   * restarted the scan at the element's first byte on every new chunk while
   * keeping the depth counter from the previous pass — so every re-seen '{'
   * incremented depth again, it never returned to zero, and boundaries were
   * missed. Measured: 12 elements found in 105 MB of a 122k-record array.
   * Resume where we stopped instead. */
  size_t scan_pos;
  int    in_elem;

  long   emitted, scanned, oversize, malformed;
  long   max_records;    /* 0 = unlimited                                   */
  int    hit_ceiling;
  int    done;           /* array closed                                    */

  const char *path;      /* dotted path to the array, or NULL/"" for root   */
} js_ctx;

static int js_reserve(js_ctx *c, size_t extra) {
  if (c->len + extra + 1 <= c->cap) return 1;
  size_t want = c->cap ? c->cap : 65536;
  while (want < c->len + extra + 1) want *= 2;
  char *n = realloc(c->buf, want);
  if (!n) return 0;
  c->buf = n;
  c->cap = want;
  return 1;
}

/* Drop everything before `upto`, keeping the tail. Called once per element so
 * the buffer never accumulates the file. */
static void js_consume(js_ctx *c, size_t upto) {
  if (upto == 0) return;
  if (upto >= c->len) { c->len = 0; return; }
  memmove(c->buf, c->buf + upto, c->len - upto);
  c->len -= upto;
}

/* Find the '[' that opens the array we want.
 *
 * Root case: the first '[' in the document. Nested case: the last segment of
 * the dotted path used as an object key, then the next '['. This deliberately
 * does not implement full path resolution — anything deeper than one nested
 * array would mean buffering the enclosing object, which is the very thing this
 * file exists to avoid. */
static int js_find_array(js_ctx *c) {
  int star = c->path && !strcmp(c->path, "*");
  if (!c->path || !*c->path || star) {
    for (size_t i = 0; i < c->len; i++) {
      if (c->buf[i] == '[') { js_consume(c, i + 1); c->started = 1; return 1; }
      if (c->buf[i] == '{') break;   /* enclosing object: need the key below */
    }
  }
  /* "*" is jsonlist's "find the array of records" (jsonlist_find_array). It
   * used to fall through to a search for the KEY "*", which no document has,
   * so a "*" row over an enveloped body never started and returned 0 — an
   * empty that was a shape failure. Streaming cannot compare arrays by size
   * as the buffered resolver does; it takes the first array whose first
   * element is an object, the record shape every other path asks for. */
  if (star) {
    for (size_t i = 0; i < c->len; i++) {
      if (c->buf[i] != '[') continue;
      size_t j = i + 1;
      while (j < c->len && (c->buf[j] == ' ' || c->buf[j] == '\n' ||
                            c->buf[j] == '\r' || c->buf[j] == '\t')) j++;
      if (j >= c->len) break;                /* need more bytes to judge */
      if (c->buf[j] == '{') { js_consume(c, i + 1); c->started = 1; return 1; }
    }
    if (c->len > JS_MAX_PREFIX) js_consume(c, c->len - 4096);
    return 0;
  }
  const char *seg = c->path;
  if (seg && *seg) {
    const char *dot = strrchr(seg, '.');
    if (dot) seg = dot + 1;
    char key[128];
    snprintf(key, sizeof key, "\"%s\"", seg);
    size_t klen = strlen(key);
    if (c->len >= klen) {
      for (size_t i = 0; i + klen <= c->len; i++) {
        if (memcmp(c->buf + i, key, klen) != 0) continue;
        for (size_t j = i + klen; j < c->len; j++) {
          char ch = c->buf[j];
          if (ch == ':' || ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') continue;
          if (ch == '[') { js_consume(c, j + 1); c->started = 1; return 1; }
          break;                       /* key present but not an array here */
        }
      }
    }
  }
  /* Not found yet. Keep a bounded tail so a key split across two chunks is
   * still matched, and discard the rest rather than growing without limit. */
  if (c->len > JS_MAX_PREFIX) js_consume(c, c->len - 4096);
  return 0;
}

/* Emit one complete element. Reuses jsonlist_emit's "." mode so a streamed row
 * is labelled by exactly the same rules as a buffered one — no second copy of
 * the field-name precedence to drift out of sync. */
static void js_emit_elem(js_ctx *c, const char *s, size_t n) {
  c->scanned++;
  if (n == 0 || n > JS_MAX_ELEM) { c->oversize++; return; }
  char *z = malloc(n + 1);
  if (!z) { c->malformed++; return; }
  memcpy(z, s, n);
  z[n] = 0;
  cJSON *el = jo_json_parse(z);
  free(z);
  /* "counted" used to mean only `scanned`, which nothing reads: an element the
   * boundary scan handed over but cJSON could not parse was dropped with no
   * trace in the data at all. Count it separately so the disclosure below
   * fires — a record we saw and could not use is a shortfall, not an absence. */
  if (!el) { c->malformed++; return; }
  c->emitted += jsonlist_emit(c->sink, c->source_id, el, ".",
                              c->record_type, c->lang, c->tags_json);
  cJSON_Delete(el);
}

/* Scan the buffer for complete elements and emit them, consuming as we go.
 *
 * Invariant: when this returns with in_elem set, buf[0] is the first byte of
 * the partial element and scan_pos is how much of it has been examined, with
 * depth/instr/esc describing the state at exactly that point. The next chunk
 * therefore resumes rather than restarts, which is what keeps depth honest. */
static void js_scan(js_ctx *c) {
  for (;;) {
    if (!c->in_elem) {
      /* skip separators and detect the end of the array */
      size_t i = 0;
      while (i < c->len) {
        char ch = c->buf[i];
        if (ch == ']') { c->done = 1; c->len = 0; return; }
        if (ch == ',' || ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') { i++; continue; }
        break;
      }
      if (i) js_consume(c, i);
      if (c->len == 0) return;
      if (c->max_records && c->emitted >= c->max_records) {
        c->hit_ceiling = 1; c->done = 1; c->len = 0; return;
      }
      /* the element now starts at buf[0] — js_consume above guaranteed it */
      c->in_elem = 1; c->depth = 0; c->instr = 0; c->esc = 0;
      c->scan_pos = 0;
    }

    size_t i = c->scan_pos;
    int closed = 0;
    size_t end = 0;                       /* one past the element's last byte */
    for (; i < c->len; i++) {
      char d = c->buf[i];
      if (c->instr) {
        if (c->esc) c->esc = 0;
        else if (d == '\\') c->esc = 1;
        else if (d == '"') c->instr = 0;
        continue;
      }
      if (d == '"') { c->instr = 1; continue; }
      if (d == '{' || d == '[') { c->depth++; continue; }
      if (d == ']' && c->depth == 0) {
        /* the enclosing array's own ']' ends a trailing scalar element; it is
         * NOT a nested close, so it must not take depth to -1. The ']' stays in
         * the buffer for the separator pass to see as the end of the array. */
        closed = 1; end = i; break;
      }
      if (d == '}' || d == ']') {
        c->depth--;
        if (c->depth == 0) { closed = 1; end = i + 1; break; }
        continue;
      }
      /* a scalar element (string/number/true/null) ends at a depth-0 delimiter */
      if (c->depth == 0 && (d == ',' || d == ']')) { closed = 1; end = i; break; }
    }

    if (!closed) {
      c->scan_pos = c->len;               /* resume here when more bytes land */
      if (c->len > JS_MAX_ELEM) {         /* lost sync, or an absurd record   */
        c->oversize++;
        c->in_elem = 0; c->len = 0; c->scan_pos = 0;
      }
      return;
    }

    js_emit_elem(c, c->buf, end);
    c->in_elem = 0;
    c->scan_pos = 0;
    js_consume(c, end);
  }
}

static size_t js_write(char *ptr, size_t sz, size_t nm, void *ud) {
  js_ctx *c = (js_ctx *)ud;
  size_t n = sz * nm;
  if (c->done) return n;                 /* array closed; drain the rest */
  if (!js_reserve(c, n)) return 0;
  memcpy(c->buf + c->len, ptr, n);
  c->len += n;
  if (!c->started && !js_find_array(c)) return n;
  js_scan(c);
  return n;
}

int jsonstream_emit(intel_sink *sink, const char *source_id, const char *url,
                    int timeout_ms, const char *path, const char *record_type,
                    const char *lang, const char *tags_json) {
  if (!sink || !url || !*url) return -1;

  /* This file drives libcurl directly — a body this size cannot go through
   * http_request(), which buffers — and so it used to inherit NONE of
   * http_request()'s policy: no per-connection SSRF re-check (a 302 into
   * 169.254.169.254 was followed), no host gate (a multi-minute stream
   * ignored the per-host cap the rest of the fleet honours), no url_override
   * repair, and a "Mozilla/5.0" agent the project rules out (httpclient.h:
   * identify, never impersonate a browser). Each is now the same mechanism
   * http_request() uses, not a copy of it. No credential headers are sent
   * here, so an override crossing hosts has nothing to strip. */
  const char *eff = url_override_apply(url);
  if (eff && eff != url && strcmp(eff, url) != 0) {
    fprintf(stderr, "[url-override] rewrite %.*s%s -> %.*s%s\n", HP_LOGURL(url),
            HP_LOGURL(eff));
    url = eff;
  }

  /* A host that needs a configured credential before any request (SEC's
   * contact address): http_request() refuses it, and this path drives curl
   * itself, so it has to ask the same question or it sends the request
   * http_request() would not. Gated, not failed and not empty. */
  { const char *need = http_host_needs_credential(url);
    if (need) {
      const char *envs[] = { need, NULL };
      char *ru = pw_url_redact(url, NULL);
      jo_needs_credential(sink, source_id, source_id, envs, ru ? ru : "",
                          "set it on the Keys screen or in the environment");
      free(ru);
      return 0;
    } }

  /* The SSRF floor, before a byte moves. A blocked destination is an explicit
   * failure, not a silent skip. */
  int hg = hostgate_url_check(url);
  if (hg != HG_URL_OK) {
    fprintf(stderr, "[%s] blocked: %s\n", source_id, hostgate_url_reason(hg));
    return -1;
  }

  js_ctx c;
  memset(&c, 0, sizeof c);
  c.sink = sink; c.source_id = source_id; c.record_type = record_type;
  c.lang = lang; c.tags_json = tags_json; c.path = path;
  c.max_records = jo_env_long_strict("JO_JSONSTREAM_MAX_RECORDS", 0, 1, LONG_MAX);

  http_client_global_init();
  CURL *e = curl_easy_init();
  if (!e) { free(c.buf); return -1; }
  curl_easy_setopt(e, CURLOPT_URL, url);
  curl_easy_setopt(e, CURLOPT_WRITEFUNCTION, js_write);
  curl_easy_setopt(e, CURLOPT_WRITEDATA, &c);
  http_easy_harden(e);     /* redirects, protocol pins, per-hop SSRF check */
  curl_easy_setopt(e, CURLOPT_ACCEPT_ENCODING, "");   /* let curl gunzip */
  { const char *ua = http_ua_override(url);
    curl_easy_setopt(e, CURLOPT_USERAGENT, ua ? ua : JO_USER_AGENT); }
  curl_easy_setopt(e, CURLOPT_TIMEOUT_MS,
                   (long)(timeout_ms > 0 ? timeout_ms : 900000));
  curl_easy_setopt(e, CURLOPT_CONNECTTIMEOUT, 20L);
  curl_easy_setopt(e, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(e, CURLOPT_FAILONERROR, 1L);

  /* Host gate, held for the whole stream: it IS one request in flight. The
   * wait budget is capped at 30 s (http_request's default) rather than this
   * call's 15-minute transfer timeout, which is a body budget, not a queue
   * budget. Fails open, counted, exactly as for http_request. */
  int gated = hostgate_acquire(url, (timeout_ms > 0 && timeout_ms < 30000)
                                    ? timeout_ms : 30000);
  CURLcode rc = curl_easy_perform(e);
  if (gated) hostgate_release(url);
  long status = 0;
  curl_easy_getinfo(e, CURLINFO_RESPONSE_CODE, &status);
  curl_off_t got = 0;
  curl_easy_getinfo(e, CURLINFO_SIZE_DOWNLOAD_T, &got);
  curl_easy_cleanup(e);

  int transport_failed = (rc != CURLE_OK && c.emitted == 0);
  free(c.buf);

  if (transport_failed) {
    fprintf(stderr, "[%s] stream failed: %s (status %ld)\n",
            source_id, curl_easy_strerror(rc), status);
    return -1;
  }
  /* A 2xx body in which the array was never found is not an empty register:
   * it is a body of another shape (an error envelope, an HTML page, a path
   * that no longer resolves). It used to return 0 — an honest-looking empty
   * for a fetch that delivered nothing usable. An empty array "[]" DOES
   * start, so a real empty still returns 0. */
  if (!c.started) {
    fprintf(stderr, "[%s] the body (%lld bytes, status %ld) holds no array at "
            "path \"%s\" — not a feed of the expected shape\n", source_id,
            (long long)got, status, path ? path : "");
    return -1;
  }

  /* Anything left on the table is disclosed as data. `done` false means the
   * array never closed — we were cut off mid-file and the true total is
   * unknown, which is exactly the case a log line would hide. That holds
   * whatever curl said: an array still open when the transfer ended with
   * CURLE_OK is a short body, and used to pass without a notice. */
  int short_read = !c.done || c.hit_ceiling ||
                   c.oversize > 0 || c.malformed > 0;
  if (short_read) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "source_id", source_id);
    { char *ru = pw_url_redact(url, NULL);
      cJSON_AddStringToObject(p, "endpoint", ru ? ru : "");
      free(ru); }
    cJSON_AddNumberToObject(p, "records_used", (double)c.emitted);
    cJSON_AddNumberToObject(p, "elements_scanned", (double)c.scanned);
    cJSON_AddNumberToObject(p, "bytes_downloaded", (double)got);
    if (c.oversize)
      cJSON_AddNumberToObject(p, "elements_too_large_skipped", (double)c.oversize);
    if (c.malformed)
      cJSON_AddNumberToObject(p, "elements_unparseable_skipped", (double)c.malformed);
    cJSON_AddStringToObject(p, "records_available",
      c.done ? "all of them" : "unknown — the array never closed");
    cJSON_AddStringToObject(p, "reason",
      c.hit_ceiling ? "JO_JSONSTREAM_MAX_RECORDS ceiling stopped the walk"
                    : (c.oversize && c.done)
                      ? "some elements exceeded the per-element size limit and were skipped"
                      : (c.malformed && c.done)
                        ? "some elements could not be parsed and were skipped"
                        : "the transfer ended before the array closed");
    cJSON_AddStringToObject(p, "remedy",
      "raise $JO_JSONSTREAM_MAX_RECORDS, or re-run — see docs/SOURCE_EXHAUSTIVENESS.md");
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    char title[224];
    if (c.done)      /* array closed, but some elements were skipped */
      snprintf(title, sizeof title, "%s streamed %ld of %ld elements",
               source_id, c.emitted, c.scanned);
    else
      snprintf(title, sizeof title, "%s streamed %ld records and stopped early",
               source_id, c.emitted);
    intel_item note = {0};
    note.remote_key      = "truncation";
    note.title           = title;
    note.lang            = "en";
    note.record_type     = "collector-truncation-notice";
    note.properties_json = pj ? pj : "{}";
    note.tags_json       = "[\"truncation-notice\"]";
    sink->emit(sink, &note);
    free(pj);
  }

  fprintf(stderr, "[%s] streamed %ld of %ld elements from %lld bytes%s\n",
          source_id, c.emitted, c.scanned, (long long)got,
          c.done ? "" : " (INCOMPLETE)");
  return (int)c.emitted;
}
