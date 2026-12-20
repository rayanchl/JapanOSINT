/* lib/jocore.h — the micro-helpers every collector rewrote for itself.
 *
 * A census of the collectors/sources tree found the same dozen-odd four-line
 * functions copied 300+ times under a dozen different names (`sv`, `jsv`,
 * `asv`, `sstr`, `jstr`; `numv`, `anum`, `numf`; `add_str`, `add_s`,
 * `add_num`, `add_n`; `uri_encode`, `urlenc`, `uric`, `url_encode`,
 * `url_encode_dup`; `round4`, `uid_tail`, `utf8_trunc`, `next_line`, …).
 * Every copy is a place the fleet can drift: the NULL-`valuestring` guard, the
 * `isalnum` locale trap and the UTF-8-safe truncation each existed in some
 * copies and not others. One implementation each, here.
 *
 * Header-only and `static inline` on purpose: collectors are 1,000 separate
 * translation units, most use one or two of these, and `static inline` in a
 * header neither emits an unused-function warning nor needs a .c file.
 *
 * NAMING: the canonical name always carries the `jo_` prefix, so a converted
 * collector reads unambiguously and a stray local copy is visible at a glance.
 *
 * BEHAVIOUR: each helper is the *superset-safe* variant of the copies it
 * replaces — same return value for every input the copies handled, plus the
 * guard the strictest copy had. Nothing here changes what a collector emits.
 */
#ifndef JO_CORE_H
#define JO_CORE_H

#include "../source.h"
#include "../third_party/cJSON.h"
#include "csv.h"            /* csv_decode_sjis() — the Shift_JIS leg of jo_get */
#include "feedlib.h"        /* feed_url_host_is_jp() — the gate on that leg   */
#include "ws.h"             /* ws_last_oversize_dropped*() — jo_ws_oversize_notice */

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>        /* strncasecmp — POSIX puts it here, not string.h */
#include <time.h>
#include <sys/time.h>
#include "joclock.h"

/* ---------------------------------------------------------------- log URLs */

/* A URL as it may appear in a log line: everything before the query string
 * (keys live there: 143 hpengine rows carry {key}, and these lines go to
 * stderr, audit 2026-12-12). The same rule core/httpclient.c applies to its
 * own lines. Use as `"%.*s%s", HP_LOGURL(u)`. Moved here from lib/hpengine.c
 * so pagewalk, jsonstream and arcgis_dir log through the same one. */
static inline int jo_url_log_len(const char *u) {
  if (!u) return 0;
  size_t n = strcspn(u, "?#");
  return n > 400 ? 400 : (int)n;
}
static inline const char *jo_url_log_str(const char *u) { return u ? u : ""; }
static inline const char *jo_url_log_tail(const char *u) {
  return u && strpbrk(u, "?#") ? "?[query not logged]" : "";
}
#define HP_LOGURL(u) jo_url_log_len(u), jo_url_log_str(u), jo_url_log_tail(u)

/* ---------------------------------------------------------------- cJSON get */

/* Object field as a NON-EMPTY string, else NULL. The workhorse: `""` reads as
 * absent, which is what every collector wanted when it wrote `v->valuestring[0]`.
 * cJSON_GetObjectItem tolerates a NULL object, so `o` may be NULL. */
static inline const char *jo_sv(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  return (v && cJSON_IsString(v) && v->valuestring && v->valuestring[0])
           ? v->valuestring : NULL;
}

/* Object field as a string, EMPTY STRING INCLUDED, else NULL. Distinct from
 * jo_sv on purpose: a handful of collectors distinguish "present but blank"
 * from "absent" (blank overwrites a stale value; absent leaves it). */
static inline const char *jo_str(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  return (v && cJSON_IsString(v)) ? v->valuestring : NULL;
}

/* An already-fetched value as a string, else NULL. */
static inline const char *jo_vstr(const cJSON *v) {
  return (v && cJSON_IsString(v)) ? v->valuestring : NULL;
}

/* Object field as a number — STRICT: a numeric string is not a number.
 * Returns 1 and writes *out on success, 0 otherwise (*out untouched). */
static inline int jo_num(const cJSON *o, const char *k, double *out) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  if (!v || !cJSON_IsNumber(v)) return 0;
  *out = v->valuedouble;
  return 1;
}

/* Object field as a number, COERCING a fully-numeric string ("12.5" → 12.5,
 * "12abc" → fail). Upstreams that quote their numbers need this; upstreams
 * that use "N/A" as a value must NOT get a partial parse, hence `*end == 0`. */
static inline int jo_numf(const cJSON *o, const char *k, double *out) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  if (!v) return 0;
  if (cJSON_IsNumber(v)) { *out = v->valuedouble; return 1; }
  if (cJSON_IsString(v) && v->valuestring && v->valuestring[0]) {
    char *end = NULL;
    double d = strtod(v->valuestring, &end);
    if (end && end != v->valuestring && *end == '\0') { *out = d; return 1; }
  }
  return 0;
}

/* ---------------------------------------------------------------- cJSON put */

/* Add k=v only when v is a non-empty string. Keeps `properties` free of the
 * wall of JSON nulls the JS ports used to emit. */
static inline void jo_add_str(cJSON *o, const char *k, const char *v) {
  if (v && *v) cJSON_AddStringToObject(o, k, v);
}

/* Copy src[k] → dst[k] when it is a non-empty string. */
static inline void jo_copy_str(cJSON *dst, const cJSON *src, const char *k) {
  const char *s = jo_sv(src, k);
  if (s) cJSON_AddStringToObject(dst, k, s);
}

/* Copy src[k] → dst[k] when it is a number. */
static inline void jo_copy_num(cJSON *dst, const cJSON *src, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(src, k);
  if (cJSON_IsNumber(v)) cJSON_AddNumberToObject(dst, k, v->valuedouble);
}

/* First of `keys` (NULL-terminated) present as a non-empty string, else NULL.
 * The "try these field names in order" idiom every upstream-shape-tolerant
 * collector needs. */
static inline const char *jo_first_sv(const cJSON *o, const char *const *keys) {
  for (int i = 0; keys[i]; i++) {
    const char *v = jo_sv(o, keys[i]);
    if (v) return v;
  }
  return NULL;
}

/* Duplicate r[a], or r[b] if a is absent/null, or a JSON null. Returns a NEW
 * node the caller owns (attach it or delete it). */
static inline cJSON *jo_pick_dup(cJSON *r, const char *a, const char *b) {
  cJSON *v = cJSON_GetObjectItem(r, a);
  if (v && !cJSON_IsNull(v)) return cJSON_Duplicate(v, 1);
  v = cJSON_GetObjectItem(r, b);
  if (v && !cJSON_IsNull(v)) return cJSON_Duplicate(v, 1);
  return cJSON_CreateNull();
}

/* Copy r[ik] → p[k], or an explicit JSON null when absent. Unlike
 * jo_copy_str, these two keep the key present-but-null on purpose: they back
 * fixed-shape property blocks where a client reads by key. */
static inline void jo_put_or_null(cJSON *p, const char *k,
                                  cJSON *r, const char *ik) {
  cJSON *v = cJSON_GetObjectItem(r, ik);
  cJSON_AddItemToObject(p, k, v ? cJSON_Duplicate(v, 1) : cJSON_CreateNull());
}

static inline void jo_put_str_or_null(cJSON *p, const char *outk,
                                      cJSON *r, const char *ink) {
  cJSON *v = cJSON_GetObjectItem(r, ink);
  if (v && cJSON_IsString(v) && v->valuestring[0])
    cJSON_AddStringToObject(p, outk, v->valuestring);
  else
    cJSON_AddItemToObject(p, outk, cJSON_CreateNull());
}

/* ------------------------------------------------------------------ numbers */

/* Round to 4 decimals (~11 m of latitude) — the fleet's coordinate precision. */
static inline double jo_round4(double v) { return floor(v * 1e4 + 0.5) / 1e4; }

/* An already-fetched value as a number, coercing a LEADING numeric prefix
 * ("12 km" → 12). Deliberately laxer than jo_numf, which requires the whole
 * string to be numeric — the copies this replaces read free-text measurement
 * fields where the unit follows the number. */
static inline int jo_num_of(cJSON *v, double *out) {
  if (!v) return 0;
  if (cJSON_IsNumber(v)) { *out = v->valuedouble; return 1; }
  if (cJSON_IsString(v) && v->valuestring && v->valuestring[0]) {
    char *e;
    double d = strtod(v->valuestring, &e);
    if (e != v->valuestring) { *out = d; return 1; }
  }
  return 0;
}

/* "AS64512" / "64512" / " AS 64512" → 64512; 0 when it is not a plain ASN.
 * Trailing junk is rejected rather than truncated: an ASN is an identity, and
 * a partially parsed one silently attributes a prefix to the wrong network. */
static inline unsigned long jo_parse_asn(const char *s) {
  if (!s) return 0;
  while (*s == ' ') s++;
  if ((s[0] == 'A' || s[0] == 'a') && (s[1] == 'S' || s[1] == 's')) s += 2;
  if (!*s) return 0;
  char *end = NULL;
  unsigned long v = strtoul(s, &end, 10);
  if (!end || end == s) return 0;
  while (*end == ' ') end++;
  if (*end) return 0;
  if (v == 0 || v > 4294967295UL) return 0;
  return v;
}

/* Strict dotted-quad test (no CIDR, no leading zeros longer than 3 digits). */
static inline int jo_is_ipv4(const char *s) {
  int parts = 0;
  while (*s) {
    int v = 0, d = 0;
    while (*s >= '0' && *s <= '9') {
      v = v * 10 + (*s - '0'); s++; d++;
      if (v > 255) return 0;
    }
    if (!d || d > 3) return 0;
    parts++;
    if (*s == '.') { s++; if (!*s) return 0; }
    else if (*s) return 0;
  }
  return parts == 4;
}

/* "lat,lon" / "lat lon" / "lat;lon" → two finite, in-range doubles. Anything
 * trailing the pair is a parse failure, not something to ignore: a coordinate
 * read out of a malformed string is a fabricated pin. */
static inline int jo_parse_coord(const char *s, double *lat, double *lon) {
  if (!s) return 0;
  char *end = NULL;
  double a = strtod(s, &end);
  if (end == s) return 0;
  while (*end == ' ' || *end == ',' || *end == ';') end++;
  const char *p2 = end;
  double b = strtod(p2, &end);
  if (end == p2) return 0;
  while (*end == ' ') end++;
  if (*end) return 0;
  if (a < -90.0 || a > 90.0 || b < -180.0 || b > 180.0) return 0;
  *lat = a; *lon = b;
  return 1;
}

/* ------------------------------------------------------------------ strings */

/* Truncate to at most max_bytes WITHOUT splitting a UTF-8 sequence: back off
 * over any 10xxxxxx continuation byte first. Splitting mid-sequence is what
 * put ~1,000 rows of invalid UTF-8 into `summary` and its FTS mirror. */
static inline void jo_utf8_trunc(char *s, size_t max_bytes) {
  if (!s) return;
  if (strlen(s) <= max_bytes) return;
  while (max_bytes > 0 && ((unsigned char)s[max_bytes] & 0xC0) == 0x80) max_bytes--;
  s[max_bytes] = 0;
}

/* snprintf() into a fixed buffer, cut at a UTF-8 boundary. A plain snprintf
 * cuts at the byte, so a long bio or post text left the last character
 * half-written: BLUESKY_ACTOR_SEARCH stored a summary Python's sqlite3
 * cannot decode (pivot sweep 2026-12-04, finding E). Formats into a scratch
 * buffer large enough for the whole result, then jo_utf8_trunc()s it to fit.
 * Returns the length written. */
static inline size_t jo_snprintf_utf8(char *dst, size_t cap, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
static inline size_t jo_snprintf_utf8(char *dst, size_t cap, const char *fmt, ...) {
  if (!dst || !cap) return 0;
  va_list ap;
  va_start(ap, fmt);
  int need = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  if (need < 0) { dst[0] = 0; return 0; }
  char *tmp = (char *)malloc((size_t)need + 1);
  if (!tmp) { dst[0] = 0; return 0; }
  va_start(ap, fmt);
  vsnprintf(tmp, (size_t)need + 1, fmt, ap);
  va_end(ap);
  jo_utf8_trunc(tmp, cap - 1);
  size_t n = strlen(tmp);
  memcpy(dst, tmp, n + 1);
  free(tmp);
  return n;
}

/* Case-insensitive (ASCII) strstr. strcasestr() itself is a GNU/BSD
 * extension: glibc declares it only under _GNU_SOURCE, which this tree does
 * not define, so on the Linux CI it was implicitly declared — an int return
 * truncating a 64-bit pointer, and a hard error from GCC 14 on. macOS hid that
 * by declaring it unconditionally. Same contract as strcasestr: an empty
 * needle matches at `hay`, NULL when absent. */
static inline char *jo_strcasestr(const char *hay, const char *needle) {
  if (!hay || !needle) return NULL;
  size_t nl = strlen(needle);
  if (!nl) return (char *)hay;
  int c0 = tolower((unsigned char)needle[0]);
  for (const char *p = hay; *p; p++)
    if (tolower((unsigned char)*p) == c0 && strncasecmp(p, needle, nl) == 0)
      return (char *)p;
  return NULL;
}

/* DOES THIS BODY'S OWN <title> SAY THE SITE IS IN MAINTENANCE?
 *
 * A site in maintenance mode serves ONE page to every path, so neither the
 * status nor the path tells a caller anything. Measured 2026-11-07 on two
 * unrelated Japanese publishers within the same hour:
 *
 *   www.finmac.or.jp  /news/ -> 200, /tokei-siryo/index_03/ -> 200, and a path
 *                     that cannot exist -> 404, all three the same 7,249 bytes
 *                     (md5 d5b3d549), <title>メンテナンス中｜FINMAC</title>
 *   gbank.gsj.jp      the geothermal KML -> 200 with 160 bytes of
 *                     <title>メンテナンス中</title>
 *
 * Four registered rows between them read `rc=0 records=0` with nothing stored
 * and nothing said. THE REMEDY IS THE OPPOSITE OF EVERY OTHER REFUSAL SHAPE IN
 * THIS TREE: wait and re-read the row. A reader told "the endpoint may have
 * moved" re-points a row whose publisher is back the next morning, and that
 * turns a validated row into an unvalidated one.
 *
 * WHY THE TITLE AND NOT THE BODY. "Maintenance" is ordinary data here — road
 * maintenance, aircraft maintenance, maintenance of a register — so a
 * substring test over a whole body would read a works register as a refusal,
 * which is the mistake rule 1's `hptest` 45b already blocks for "access
 * denied". A page whose TITLE says it is under maintenance is making the
 * statement ABOUT ITSELF. `hptest` 59-59e, with 59c the control.
 *
 * It lives HERE rather than in lib/hpengine.c because the second sighting was
 * a bespoke collector, which no engine test can reach — this file's own
 * recurring lesson, met again within the hour of writing the engine copy. */
static inline int jo_title_says_maintenance(const char *body) {
  if (!body) return 0;
  const char *t = jo_strcasestr(body, "<title");
  if (!t) return 0;
  const char *gt = strchr(t, '>');
  if (!gt) return 0;
  const char *end = jo_strcasestr(gt, "</title");
  if (!end || end <= gt) return 0;
  size_t n = (size_t)(end - gt - 1);
  if (n >= 512) n = 511;                        /* a title, not a document */
  char title[512];
  memcpy(title, gt + 1, n);
  title[n] = 0;
  return jo_strcasestr(title, "\xe3\x83\xa1\xe3\x83\xb3\xe3\x83\x86\xe3\x83"
                              "\x8a\xe3\x83\xb3\xe3\x82\xb9\xe4\xb8\xad") ||
         jo_strcasestr(title, "under maintenance") ||
         jo_strcasestr(title, "maintenance mode") ||
         jo_strcasestr(title, "site maintenance") ||
         jo_strcasestr(title, "scheduled maintenance") ||
         jo_strcasestr(title, "temporarily unavailable");
}

/* IS THIS BODY AN HTML DOCUMENT? Markup at the START of the body, never
 * anywhere in it: `hptest` 58f caught the first version of this reading a CSV
 * cell that contained `<html>` as a page. One definition, because three
 * separate phrase tests depend on knowing what kind of body they are reading —
 * rule 1's "a phrase test is a test of the body's OWN words, so it needs to
 * know what kind of body it is reading". lib/hpengine.c's hp_body_is_html
 * delegates here. */
#define JO_HTML_SNIFF FEED_HTML_SNIFF
/* The body lives in lib/feedlib.h (feed_body_is_html) since the 2026-11-29
 * merge, so the walkers that cannot include this header share it. */
static inline int jo_body_is_html(const char *body) {
  return feed_body_is_html(body);
}

/* OVERPASS REPORTS A FAILED QUERY INSIDE A PARSEABLE HTTP 200.
 *
 * Measured 2026-11-29 on maps.mail.ru's Overpass mirror (API 0.7.62.4), the
 * one mirror that answered from the measuring container. A query forced to
 * time out (`[timeout:1]` over all of Japan's highways) and one forced out of
 * memory (`[maxsize:1048576]`) each answer HTTP 200, `application/json`,
 * about 400 bytes:
 *
 *   {"version":0.6,"generator":"Overpass API …","osm3s":{…},"elements":[],
 *    "remark":"runtime error: Query timed out in \"query\" at line 1 after 2 seconds."}
 *   … "remark":"runtime error: Query ran out of memory in \"query\" at line 1.
 *               It would need at least 32 MB of RAM to continue."
 *
 * The control, a query that matches nothing, answers the same envelope with
 * `"elements":[]` and NO `remark` member. So the two were byte-for-byte the
 * same to every reader in this tree that looked at `elements` alone: a mirror
 * that timed out mid-query read as an honest empty, rc=0 — rule 1's refusal
 * wearing a success status, with the publisher's own field for it unread.
 *
 * Narrow on purpose: a root-level STRING `remark` that begins "runtime error"
 * (both measured wordings do). Returns the remark's own text for the log
 * line, or NULL. It answers whatever `elements` holds: a caller that can ask
 * another mirror (lib/overpass.c) drops a partial list with it, and a caller
 * that cannot (lib/hpengine.c, OVERPASS_GLOBAL) asks only when it was handed
 * no elements, so that what one request did return is kept.
 * lib/overpass.h exports the same rule as overpass_doc_runtime_error(). */
static inline const char *jo_overpass_runtime_error(const cJSON *doc) {
  if (!doc || !cJSON_IsObject(doc)) return NULL;
  const cJSON *r = cJSON_GetObjectItemCaseSensitive(doc, "remark");
  if (!r || !cJSON_IsString(r) || !r->valuestring) return NULL;
  if (strncmp(r->valuestring, "runtime error", 13) != 0) return NULL;
  return r->valuestring;
}

/* A MAINTENANCE NOTICE WITH NO <title> AT ALL, on a status that already
 * failed. This is the second route to the same finding as
 * jo_title_says_maintenance above, and it exists because that one could not
 * see the largest instance of it in the tree.
 *
 * Measured 2026-11-12. 164 of the 463 rows the 2026-10-25 registry sweep read
 * SLOW are JAIRO Cloud / WEKO3 institutional repositories on 164 distinct
 * `*.repo.nii.ac.jp` subdomains (226 such rows are registered), and every one
 * answers **HTTP 503 with the same 690 bytes**, md5 1c018096, whose whole
 * <head> is one `<meta charset>`:
 *
 *   平素より本リポジトリをご利用いただき…
 *   現在システムメンテナンスのためリポジトリをご利用いただけません。
 *   停止期間： 2026年10月28日 (15:00-)
 *   Repository is temporary unavaliable due to system maintenance.
 *
 * So the publisher states the cause, in two languages, with a start date and
 * no end — and the engine's remedy for a 5xx read "re-run; if the status
 * persists the endpoint has moved or retired". It has persisted for fifteen
 * days. A reader following that remedy re-points or retires 226 live rows
 * whose publisher has posted a return notice: rule 1's recurring mistake, the
 * fifth sighting, and the one with the most rows behind it.
 *
 * The CONTROL is what makes it a host-level finding rather than a row bug, and
 * it is the same control FINMAC needed: the OAI endpoint, the site root AND a
 * path that cannot exist all answer 503 with that identical body, while
 * www.nii.ac.jp answers 200. One page to every path.
 *
 * WHY THIS MAY READ THE BODY WHERE THE TITLE TEST MAY NOT. The title test's
 * own comment gives the reason it is narrow: "maintenance" is ordinary data
 * here — road maintenance, aircraft maintenance, maintenance of a register —
 * and a substring test over a 200's body would read a works register as a
 * refusal, reclassifying a HEALTHY row. That risk does not exist here, because
 * the caller only asks on a status that already failed: nothing moves from
 * success to failure, and the only thing that changes is WHICH remedy a failed
 * row carries. Both candidate remedies begin "re-run"; the question is whether
 * the second half says "it may have moved" or "wait".
 *
 * Two conditions still hold it narrow. The body must be an HTML DOCUMENT, so a
 * data payload mentioning maintenance is not read as a notice about itself.
 * And the phrases are STATEMENTS about the service, never the bare word —
 * which is also why the measured body needed the two it actually carries: its
 * English sentence reads "temporary unavaliable", the publisher's own
 * misspelling, so "temporarily unavailable" does not match it at all. No size
 * ceiling is used: rule 1 declined to guess one across services and that holds
 * here. `hptest` 61-61e. */
static inline int jo_body_says_maintenance(const char *body) {
  if (!body || !jo_body_is_html(body)) return 0;
  return jo_strcasestr(body, "\xe3\x82\xb7\xe3\x82\xb9\xe3\x83\x86\xe3\x83"
                             "\xa0\xe3\x83\xa1\xe3\x83\xb3\xe3\x83\x86\xe3"
                             "\x83\x8a\xe3\x83\xb3\xe3\x82\xb9") ||
         jo_strcasestr(body, "\xe3\x83\xa1\xe3\x83\xb3\xe3\x83\x86\xe3\x83"
                             "\x8a\xe3\x83\xb3\xe3\x82\xb9\xe4\xb8\xad") ||
         jo_strcasestr(body, "due to system maintenance") ||
         jo_strcasestr(body, "due to maintenance") ||
         jo_strcasestr(body, "under maintenance") ||
         jo_strcasestr(body, "maintenance mode") ||
         jo_strcasestr(body, "scheduled maintenance") ||
         jo_strcasestr(body, "system maintenance");
}

/* memmem(), portably — the same story as jo_strcasestr: glibc declares it
 * only under _GNU_SOURCE. Byte search of `needle` (nl bytes) in `hay` (hl
 * bytes); an empty needle matches at `hay`. */
static inline void *jo_memmem(const void *hay, size_t hl, const void *needle, size_t nl) {
  if (!hay || !needle) return NULL;
  if (!nl) return (void *)hay;
  if (nl > hl) return NULL;
  const unsigned char *h = (const unsigned char *)hay, *n = (const unsigned char *)needle;
  for (size_t i = 0; i + nl <= hl; i++) {
    const unsigned char *p = memchr(h + i, n[0], hl - nl + 1 - i);
    if (!p) return NULL;
    i = (size_t)(p - h);
    if (!memcmp(p, n, nl)) return (void *)p;
  }
  return NULL;
}

/* ASCII-lowercase `in` into `out` (always NUL-terminated). Byte-wise and
 * ASCII-only on purpose: it must not touch UTF-8 lead/continuation bytes. */
static inline void jo_lower_buf(const char *in, char *out, size_t n) {
  size_t i = 0;
  if (n == 0) return;
  for (; in && in[i] && i + 1 < n; i++) {
    unsigned char c = (unsigned char)in[i];
    out[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : (char)c;
  }
  out[i] = 0;
}

/* Stable per-record uid tail: lowercased first 60 bytes of the url, falling
 * back to the name. Deliberately NOT a hash — the tail stays greppable. */
static inline void jo_uid_tail(const char *url, const char *name,
                               char *out, size_t outsz) {
  const char *src = (url && *url) ? url : (name ? name : "");
  size_t i = 0;
  for (; src[i] && i < 60 && i + 1 < outsz; i++) {
    unsigned char c = (unsigned char)src[i];
    out[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : (char)c;
  }
  out[i] = 0;
}

/* Consume one line from *p in place: NUL-terminates it, advances *p past the
 * newline, strips a trailing CR/space/tab and leading space/tab. Returns the
 * line, or NULL at end of buffer. Destructive — the buffer must be writable. */
static inline char *jo_next_line(char **p) {
  char *s = *p;
  if (!s || !*s) return NULL;
  char *e = strchr(s, '\n');
  if (e) { *e = '\0'; *p = e + 1; }
  else   { *p = s + strlen(s); }
  size_t n = strlen(s);
  while (n && (s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = '\0';
  while (*s == ' ' || *s == '\t') s++;
  return s;
}

/* Same, but strips ONLY the CR. CSV and fixed-width feeds carry significant
 * leading/trailing whitespace inside a field, so trimming would corrupt them. */
static inline char *jo_next_line_cr(char **p) {
  char *s = *p;
  if (!s || !*s) return NULL;
  char *e = strchr(s, '\n');
  if (e) { *e = '\0'; *p = e + 1; }
  else   { *p = s + strlen(s); }
  size_t n = strlen(s);
  while (n && s[n - 1] == '\r') s[--n] = '\0';
  return s;
}

/* ASCII-lowercase one char. */
static inline char jo_lc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

/* Case-insensitive strstr (ASCII folding only, so UTF-8 bytes pass through
 * untouched). Not in the C standard; every collector that wanted it wrote it. */
static inline const char *jo_stristr(const char *h, const char *n) {
  if (!h || !n || !*n) return NULL;
  size_t nl = strlen(n);
  for (; *h; h++) {
    if (tolower((unsigned char)*h) == tolower((unsigned char)*n)) {
      size_t k = 1;
      while (k < nl && h[k] && tolower((unsigned char)h[k]) == tolower((unsigned char)n[k])) k++;
      if (k == nl) return h;
    }
  }
  return NULL;
}

/* Cheap "does this start like an ISO date" test — YYYY- prefix. Used to decide
 * whether a published_at can be stored as-is or needs normalising. */
static inline int jo_looks_iso(const char *s) {
  return s && strlen(s) >= 8 &&
         isdigit((unsigned char)s[0]) && isdigit((unsigned char)s[1]) &&
         isdigit((unsigned char)s[2]) && isdigit((unsigned char)s[3]) &&
         s[4] == '-';
}

/* A plausible search keyword: 2–128 bytes, no control characters. The guard
 * on entity-pivot services so a stray control byte cannot reach a query. */
static inline int jo_looks_like_keyword(const char *s) {
  if (!s) return 0;
  size_t n = strlen(s);
  if (n < 2 || n > 128) return 0;
  for (const char *p = s; *p; p++)
    if ((unsigned char)*p < 0x20) return 0;
  return 1;
}

/* Index of `name` in a parsed CSV header row, or -1. */
static inline int jo_col_of(char **hdr, int nh, const char *name) {
  for (int i = 0; i < nh; i++)
    if (hdr[i] && strcmp(hdr[i], name) == 0) return i;
  return -1;
}

/* Field i of a parsed CSV row, or NULL when out of range, empty, or the "-"
 * that these feeds use for "no value". */
static inline const char *jo_field(char **f, int nf, int i) {
  if (i < 0 || i >= nf || !f[i] || !f[i][0] || strcmp(f[i], "-") == 0) return NULL;
  return f[i];
}

/* Resolve `href` against `base`: absolute stays, root-relative gets base's
 * scheme+host, anything else is appended to the host. Deliberately not a full
 * RFC-3986 resolver — the pages these scrapers read only produce those forms. */
static inline void jo_abs_url(const char *href, const char *base,
                              char *out, size_t n) {
  if (href && (strncmp(href, "http://", 7) == 0 || strncmp(href, "https://", 8) == 0)) {
    snprintf(out, n, "%s", href);
    return;
  }
  const char *p = base;
  int slashes = 0;
  while (*p) {
    if (*p == '/') { slashes++; if (slashes == 3) break; }
    p++;
  }
  size_t hostlen = (size_t)(p - base);
  if (href && href[0] == '/') snprintf(out, n, "%.*s%s", (int)hostlen, base, href);
  else snprintf(out, n, "%.*s/%s", (int)hostlen, base, href ? href : "");
}

/* -------------------------------------------------------------------- time */

/* The ISO-8601 formatters (jo_iso_fmt, jo_iso_now*, jo_sql_now) live in
 * joclock.h with the clocks — the one clock/time-format header. */

/* `days` before now as a bare ISO date (UTC) — the `from=` half of every
 * windowed API query. On the (impossible in practice) gmtime failure it writes
 * "0000-00-00" rather than a plausible date: a wrong window is worse than an
 * obviously broken one. */
static inline void jo_days_ago_iso(int days, char *out, size_t n) {
  time_t t = time(NULL) - (time_t)days * 86400;
  struct tm tmv;
  int ok;
#if defined(_WIN32)
  ok = (gmtime_s(&tmv, &t) == 0);
#else
  ok = (gmtime_r(&t, &tmv) != NULL);
#endif
  if (!ok) { snprintf(out, n, "0000-00-00"); return; }
  strftime(out, n, "%Y-%m-%d", &tmv);
}

/* ---------------------------------------------------------------------- URL */

/* RFC-3986 %-encode into a malloc'd buffer (caller frees). Unreserved set is
 * the strict `A-Za-z0-9-_.~`. NULL input encodes as "". */
static inline char *jo_urlencode(const char *s) {
  if (!s) s = "";
  size_t n = strlen(s);
  char *out = (char *)malloc(n * 3 + 1);
  if (!out) return NULL;
  static const char hx[] = "0123456789ABCDEF";
  size_t j = 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
      out[j++] = (char)c;
    else { out[j++] = '%'; out[j++] = hx[c >> 4]; out[j++] = hx[c & 15]; }
  }
  out[j] = 0;
  return out;
}

/* Same encoding into a caller-supplied buffer; truncates rather than overflows. */
static inline void jo_urlencode_buf(const char *s, char *out, size_t cap) {
  size_t o = 0;
  if (cap == 0) return;
  for (const char *p = s ? s : ""; *p && o + 4 < cap; p++) {
    unsigned char c = (unsigned char)*p;
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
      out[o++] = (char)c;
    else o += (size_t)snprintf(out + o, cap - o, "%%%02X", c);
  }
  out[o] = 0;
}

/* JS encodeURIComponent's set: unreserved PLUS `!~*'()`. Several upstreams
 * (ArcGIS, ODPT, some ckan instances) were ported from JS against exactly
 * this set, and widening it changes the request they send — kept separate
 * from jo_urlencode_buf for that reason. */
static inline void jo_uri_encode_buf(const char *in, char *out, size_t cap) {
  static const char keep[] = "-_.!~*'()";
  size_t w = 0;
  if (cap == 0) return;
  for (const unsigned char *p = (const unsigned char *)(in ? in : ""); *p && w + 4 < cap; p++) {
    unsigned char c = *p;
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || strchr(keep, c))
      out[w++] = (char)c;
    else { snprintf(out + w, cap - w, "%%%02X", c); w += 3; }
  }
  out[w] = 0;
}

/* --------------------------------------------------------------- env / HTTP */

/* Non-empty env var value, or NULL. Key-gated sources use this to return an
 * honest empty instead of firing a credential-less request. */
static inline const char *jo_env(const char *name) {
  const char *v = jo_getenv(name);   /* a workspace's key first (source.h) */
  return (v && *v) ? v : NULL;
}

/* Strict UTF-8 validation. The implementation lives next to the transcoder it
 * guards (lib/csv.c) so feedlib and the collectors share one copy; the jo_
 * name is kept because 134 collectors already call it. */
static inline int jo_is_utf8(const char *s, size_t n) {
  return csv_is_utf8(s, n);
}

/* GET → malloc'd NUL-terminated body on HTTP 200 (caller frees), else NULL.
 * Logs the status under [tag]. headers may be NULL.
 *
 * Several Japanese government sites still serve Shift_JIS with no charset
 * header (customs.go.jp, soumu.go.jp). Passing those bytes through unchanged
 * persisted invalid UTF-8 into TEXT columns and their FTS mirror, which then
 * fails to decode on read. Validate; transcode only when the body is NOT
 * already valid UTF-8, so legitimate UTF-8 pages are untouched.
 *
 * AND ONLY ON A .jp HOST — the same gate feed_get_text() carries. Without it
 * this fires on any non-UTF-8 body, and Latin-1 is not UTF-8: verified with
 * GNU iconv, the ISO-8859-1 bytes of "Vær … CaféBar" decode as VALID
 * Shift_JIS and come back as "V誡 … Caf顳ar". csv_decode_sjis fails closed on
 * an undecodable body, so most European pages survived by luck; the ones
 * whose accented bytes happen to form legal SJIS pairs were silently
 * mojibake'd into intel_items and the FTS mirror. The majority of the 133
 * jo_get callers are non-Japanese (govdata.de, opendata.swiss,
 * api-adresse.data.gouv.fr, dataforsyningen.dk …), which is precisely the
 * population feed_get_text's gate was written to protect. */
/* Same, with an explicit timeout. The 20-second default is right for the ~130
 * page-sized callers and far too short for a bulk register: Switzerland's
 * consolidated sanctions list is 42 MB and takes about forty seconds on a good
 * link, so it timed out, `jo_get` returned NULL, and the collector reported a
 * clean screen. A sanctions source that reports CLEAR because the download did
 * not finish is worse than one that fails loudly, so a caller fetching a whole
 * register asks for the time it needs. */
/* The HTTP status of the last jo_get / jo_get_t / jo_get_st on this thread
 * (2026-11-07). jo_get() returns NULL for EVERY non-200 and used to keep no
 * status, so a collector could not tell "the upstream said no such record"
 * (404 / 204) from "the upstream refused or broke" (429, 5xx, a transport
 * error) — and 169 comments in collectors/sources call the NULL an "honest
 * empty" whatever caused it, which is rule 1's invisible nothing: a refused
 * fetch reading exactly like a source that ran and found nothing.
 *
 * 0 means no response at all (a transport failure: DNS, TLS, reset, timeout).
 * The slot is per thread (collectors run on worker threads) and, because this
 * header is static inline, per translation unit — which is all a caller
 * needs, since it reads the status of a fetch it made itself a line earlier. */
static inline long *jo__last_status_slot(void) {
  static __thread long st;
  return &st;
}
static inline long jo_last_status(void) { return *jo__last_status_slot(); }

/* The return code a collector should give for a NULL jo_get body, from the
 * status that produced it: 0 (an honest empty) ONLY for 204, or for 404 when
 * the caller says this API uses 404 to mean "no such entity" — an entity in
 * the URL PATH (`/package/<name>`, `/rdap/domain/<d>`). Everything else —
 * 429, 5xx, 401/403, a 404 on a QUERY endpoint (which means the endpoint
 * moved), or no response at all — is -1, so the scheduler and the dispatcher
 * record a failure and file the fetch-failure disclosure instead of "no_data".
 * A remedy must not name a knob that cannot move: this deliberately does not
 * guess at 400/422, which some APIs use for "bad query" and others for
 * "nothing found"; those stay failures until an API is measured. */
static inline int jo_fail_rc(long status, int not_found_is_empty) {
  if (status == 204) return 0;
  if (status == 404 && not_found_is_empty) return 0;
  return -1;
}

/* Fold one helper's return into a run total: a count adds, a -1 is COUNTED as
 * a failure rather than subtracted (a helper that now returns -1 on a refused
 * fetch must not make `n += helper()` under-report the records the others
 * emitted). A run ends `return (failed && n == 0) ? -1 : 0;` — failed only
 * when something failed AND nothing was emitted. */
static inline void jo_acc(int r, int *n, int *failed) {
  if (r > 0) *n += r;
  else if (r < 0) (*failed)++;
}

static inline char *jo_get_t(const source_ctx *ctx, const char *url,
                             const char *const *headers, const char *tag,
                             int timeout_ms) {
  http_response hr = {0};
  int rc = http_request(ctx->http, "GET", url, headers, NULL, 0,
                        timeout_ms > 0 ? timeout_ms : 20000, 1, &hr);
  *jo__last_status_slot() = (rc != 0) ? 0 : hr.status;
  if (rc != 0 || hr.status != 200 || !hr.body) {
    fprintf(stderr, "[%s] http status=%ld\n", tag, hr.status);
    http_response_free(&hr);
    return NULL;
  }
  char *body = hr.body;
  size_t blen = hr.body_len;
  hr.body = NULL;                 /* steal; prevent free below */
  http_response_free(&hr);
  if (body && blen && feed_url_host_is_jp(url) && !jo_is_utf8(body, blen)) {
    char *conv = csv_decode_sjis(body, blen);
    if (conv) { free(body); return conv; }
  }
  return body;
}

static inline char *jo_get(const source_ctx *ctx, const char *url,
                           const char *const *headers, const char *tag) {
  return jo_get_t(ctx, url, headers, tag, 20000);
}

/* jo_get with the status handed back (restored 2026-12-09: L11 removed it as
 * callerless; the OSINTsaas port audit's collectors read it to tell a refusal
 * from an honest empty). */
static inline char *jo_get_st(const source_ctx *ctx, const char *url,
                              const char *const *headers, const char *tag,
                              long *status) {
  char *b = jo_get_t(ctx, url, headers, tag, 20000);
  if (status) *status = jo_last_status();
  return b;
}


/* ------------------------------------------------ record-shape helpers ---- */

/* Copy every top-level member of the JSON object `json` into `p` where `p`
 * does not already carry that key (2026-11-07). Many hand-written pivots built
 * the record's fields into a JSON BODY and left `properties` as
 * {"service":…,"success":true}, so nothing that reads properties — filters,
 * the map, the analysis prompt — could see a single field. Additive: an
 * existing property is never overwritten. */
static inline void jo_props_absorb(cJSON *p, const char *json) {
  if (!p || !json) return;
  cJSON *d = cJSON_Parse(json);
  if (!cJSON_IsObject(d)) { cJSON_Delete(d); return; }
  for (cJSON *c = d->child; c; c = c->next)
    if (c->string && !cJSON_GetObjectItem(p, c->string))
      cJSON_AddItemToObject(p, c->string, cJSON_Duplicate(c, 1));
  cJSON_Delete(d);
}

/* ------------------------------------------- exhaustive-use disclosure (R7) */

/* Emit the shared `collector-truncation-notice` row.
 *
 * House rule 2 (docs/SOURCE_EXHAUSTIVENESS.md) allows a bound only when the
 * shortfall is reported IN THE DATA. lib/hpengine.c, lib/jsonlist.c and
 * lib/jsonstream.c each grew their own copy of this record; a bespoke
 * collector that caps its own loop had no way to make the same disclosure
 * short of copying forty lines, so in practice it made none at all — a
 * `#define MAX_ROWS 5000` with a silent `break` was the commonest shape in
 * the tree. This is that record, once.
 *
 * `available` is the upstream's own count when we know it (rows seen before
 * the cap bit, a declared total), or -1 for "we never found out", which is
 * itself the honest answer and is written out as such rather than guessed.
 *
 * One notice per source per endpoint: remote_key is "truncation" (+ a caller
 * scope), so the sink upserts it and a re-run refreshes the disclosure rather
 * than piling up duplicates.
 *
 * The endpoint is STORED, so it is redacted here (jo_endpoint_redact), never
 * trusted to the ~100 callers: a collector passes the URL it fetched, and a
 * key in its query string or user:pass@ in its authority would otherwise sit
 * in a shared row. */

/* scheme://host[:port]/path of `url` into `out`: userinfo dropped, the query
 * replaced by "?..." (keys live there), the fragment dropped — the same cut
 * as core/urlredact.h's url_redact, inline because this header is linked by
 * minimal tests that carry no core/ object. Always NUL-terminates (cap >= 1).
 * Returns out. */
static inline char *jo_endpoint_redact(const char *url, char *out, size_t cap) {
  if (!out || cap == 0) return out;
  out[0] = 0;
  if (!url) return out;
  size_t o = 0;
  const char *p = url;
  const char *ss = strstr(url, "://");
  if (ss) {                                  /* scheme:// */
    size_t n = (size_t)(ss + 3 - url);
    if (n >= cap) n = cap - 1;
    memcpy(out, url, n); o = n; out[o] = 0;
    p = ss + 3;
  }
  /* authority ends at / ? or #; userinfo is everything up to its last '@' */
  size_t alen = strcspn(p, "/?#");
  const char *at = NULL;
  for (size_t i = 0; i < alen; i++) if (p[i] == '@') at = p + i;
  if (at) { alen -= (size_t)(at + 1 - p); p = at + 1; }
  size_t plen = alen + strcspn(p + alen, "?#");     /* host + path */
  if (o + plen >= cap) plen = cap - 1 - o;
  memcpy(out + o, p, plen); o += plen; out[o] = 0;
  if (p[alen + strcspn(p + alen, "?#")] == '?' && o + 4 < cap) {
    memcpy(out + o, "?...", 4); o += 4; out[o] = 0;
  }
  return out;
}

static inline void jo_trunc_notice_scoped(intel_sink *sink, const char *source_id,
                                          const char *scope, const char *endpoint,
                                          long used, long available,
                                          const char *reason, const char *remedy) {
  if (!sink || !sink->emit) return;
  cJSON *p = cJSON_CreateObject();
  if (!p) return;
  if (source_id) cJSON_AddStringToObject(p, "source_id", source_id);
  if (endpoint) {
    char red[1024];
    cJSON_AddStringToObject(p, "endpoint", jo_endpoint_redact(endpoint, red, sizeof red));
  }
  cJSON_AddNumberToObject(p, "records_used", (double) used);
  if (available >= 0) cJSON_AddNumberToObject(p, "records_available", (double) available);
  else cJSON_AddStringToObject(p, "records_available",
                               "unknown — the upstream declared no total");
  cJSON_AddBoolToObject(p, "more_records_pending", 1);
  if (reason) cJSON_AddStringToObject(p, "reason", reason);
  if (remedy) cJSON_AddStringToObject(p, "remedy", remedy);
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);

  char key[160], title[320];
  if (scope && *scope) snprintf(key, sizeof key, "truncation:%s", scope);
  else                 snprintf(key, sizeof key, "truncation");
  if (available >= 0)
    snprintf(title, sizeof title, "%s used %ld of %ld available records",
             source_id ? source_id : "collector", used, available);
  else
    snprintf(title, sizeof title, "%s used %ld records and stopped at its own cap",
             source_id ? source_id : "collector", used);

  intel_item note = {0};
  note.remote_key      = key;
  note.title           = title;
  note.summary         = reason;
  note.lang            = "en";
  note.record_type     = "collector-truncation-notice";
  note.properties_json = pj ? pj : "{}";
  note.tags_json       = "[\"truncation-notice\"]";
  sink->emit(sink, &note);
  free(pj);
}

/* The common case: one cap, one endpoint, one notice. */
static inline void jo_trunc_notice(intel_sink *sink, const char *source_id,
                                   const char *endpoint, long used,
                                   long available, const char *reason,
                                   const char *remedy) {
  jo_trunc_notice_scoped(sink, source_id, NULL, endpoint, used, available,
                         reason, remedy);
}

/* ---------------------------------------------------------------------------
 * The OTHER disclosure builder, and why there are two.
 *
 * jo_trunc_notice() above and jo_truncation_notice_ex() below emit the same
 * record_type from two different property shapes, because they grew on two
 * branches at once: 32 collectors call the first, 22 (plus lib/pagewalk.c)
 * call the second. They differ in two ways that are visible to a CONSUMER, so
 * neither can be aliased onto the other without changing published data:
 *
 *   - unknown totals: jo_trunc_notice writes the STRING "unknown — the
 *     upstream declared no total" into records_available; the _ex form writes
 *     JSON null, so the field keeps one type;
 *   - the _ex form takes an `extra` object, which is how the page walk
 *     publishes pages_read / records_dropped at all.
 *
 * Converging them is a data-shape migration across 54 collectors and their
 * readers, not a merge resolution. It is stated here so the split is visible
 * rather than discovered. Prefer the _ex form in new code: null is a type, a
 * sentence is not.
 * ------------------------------------------------------------------------- */

/* ------------------------------------------------------- truncation notice */

/* Say, IN THE DATA, that this run did not use everything it fetched.
 *
 * House rule 2 (docs/SOURCE_EXHAUSTIVENESS.md): a consumer that cannot take
 * everything may bound its own view, but the bound has to be stated in-band —
 * "if anything was left unused, it is reported as data, not as a log line
 * nobody reads." For a while the only things that obeyed that were
 * lib/hpengine.c, lib/pagewalk.c, _jp_osint.inc's anchor scanner and
 * diet_records.c, each with its own hand-rolled copy of this record. Four
 * copies is how the shape drifts, and it left ~66 hand-written collectors that
 * genuinely truncate saying nothing at all.
 *
 * This is now the ONE builder: all four of those call it, so every
 * `collector-truncation-notice` row in the tree has the same record_type, the
 * same remote_key convention, the same tags and the same base properties.
 *
 *   used       records actually emitted.
 *   available  what the upstream said exists, or -1 when it did not say —
 *              NEVER guess here; a fabricated total is worse than an unknown.
 *              -1 is published as `"records_available": null`, never as 0 and
 *              never as a missing key: "unknown" has to be legible.
 *   reason     what stopped the run, in the collector's own terms.
 *   remedy     what a maintainer should change. A notice that only complains
 *              is not actionable.
 *   extra      OPTIONAL object of caller-specific facts merged into the
 *              properties alongside the six above (the page-walkers compute
 *              `pages_read` / `records_dropped` / `more_pages_pending` /
 *              `declared_max_items`, and a notice that computed a number and
 *              then dropped it would be the very thing this record exists to
 *              report). Members that collide with a base key are ignored, so
 *              no caller can redefine the stable half of the shape.
 *              OWNERSHIP: `extra` is CONSUMED — freed here on every path,
 *              including the early returns.
 *
 * The uid is derived per (source, query) so re-runs update one row rather than
 * accumulating a pile of near-identical notices. */
static inline void jo_truncation_notice_ex(intel_sink *sink, const char *source_id,
                                           const char *query, long used,
                                           long available, const char *reason,
                                           const char *remedy, cJSON *extra) {
  if (!sink || !source_id) { cJSON_Delete(extra); return; }
  cJSON *p = cJSON_CreateObject();
  if (!p) { cJSON_Delete(extra); return; }
  cJSON_AddStringToObject(p, "source_id", source_id);
  if (query) cJSON_AddStringToObject(p, "query", query);
  cJSON_AddNumberToObject(p, "records_used", (double)used);
  if (available >= 0) cJSON_AddNumberToObject(p, "records_available", (double)available);
  else                cJSON_AddNullToObject(p, "records_available");
  cJSON_AddStringToObject(p, "reason", reason ? reason : "a cap stopped the run");
  cJSON_AddStringToObject(p, "remedy",
                          remedy ? remedy : "see docs/SOURCE_EXHAUSTIVENESS.md");
  if (cJSON_IsObject(extra))
    for (const cJSON *m = extra->child; m; m = m->next) {
      if (!m->string || cJSON_GetObjectItem(p, m->string)) continue;
      cJSON *cp = cJSON_Duplicate(m, 1);
      if (cp) cJSON_AddItemToObject(p, m->string, cp);
    }
  cJSON_Delete(extra);
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);

  char key[320], title[256];
  snprintf(key, sizeof key, "%.150s|truncation:%.120s", source_id,
           query ? query : "");
  if (available >= 0)
    snprintf(title, sizeof title, "%s used %ld of %ld available records",
             source_id, used, available);
  else
    snprintf(title, sizeof title,
             "%s used %ld records and stopped before the upstream ran out",
             source_id, used);

  intel_item note = {0};
  note.remote_key      = key;
  note.title           = title;
  note.lang            = "en";
  note.record_type     = "collector-truncation-notice";
  note.properties_json = pj ? pj : "{}";
  note.tags_json       = "[\"truncation-notice\"]";
  sink->emit(sink, &note);
  free(pj);
}

/* The 7-argument form every hand-written collector already calls: the same
 * notice with no caller-specific extras. Kept as a thin wrapper so the ~70
 * existing call sites are untouched. */
static inline void jo_truncation_notice(intel_sink *sink, const char *source_id,
                                        const char *query, int used,
                                        long available, const char *reason,
                                        const char *remedy) {
  jo_truncation_notice_ex(sink, source_id, query, (long)used, available,
                          reason, remedy, NULL);
}

/* A WebSocket collector's disclosure of what lib/ws.c refused to buffer: a
 * message over $JO_WS_MAX_MSG_BYTES is dropped whole (LIB-18, ARC-01), so the
 * rows the run emitted are not everything the peer sent. Call after
 * ws_collect() with the number of rows emitted; files nothing when nothing was
 * dropped. The count of messages and their bytes go out as data (rule 2), not
 * as the stderr line ws.c also writes. */
static inline void jo_ws_oversize_notice_n(intel_sink *sink, const char *source_id,
                                           const char *endpoint, long used,
                                           int dropped, size_t bytes, size_t ceiling) {
  if (dropped <= 0) return;
  cJSON *x = cJSON_CreateObject();
  if (x) {
    cJSON_AddNumberToObject(x, "messages_dropped", (double)dropped);
    cJSON_AddNumberToObject(x, "bytes_dropped", (double)bytes);
    cJSON_AddNumberToObject(x, "max_message_bytes", (double)ceiling);
  }
  jo_truncation_notice_ex(sink, source_id, endpoint, used, -1,
    "websocket messages over the per-message ceiling were dropped whole",
    "raise JO_WS_MAX_MSG_BYTES if the upstream's messages are legitimately larger",
    x);
}
static inline void jo_ws_oversize_notice(intel_sink *sink, const char *source_id,
                                         const char *endpoint, long used) {
  jo_ws_oversize_notice_n(sink, source_id, endpoint, used,
                          ws_last_oversize_dropped(),
                          ws_last_oversize_dropped_bytes(), ws_message_ceiling());
}

/* ------------------------------------------------------- $record identity */
/* A key that is a hash of a record's OWN fields, for a register that
 * publishes no identifier on a platform that re-mints its row id whenever the
 * dataset is replaced (Socrata's `:id`). One copy, read by hpengine's
 * `id_keys = "$record"` and by the VJSON_IDKEYS shim.
 *
 * Skipped: a top-level name beginning ':' (the platform's system fields) or
 * '_' (engine annotations), and anything under `detail.` (a merged second
 * hop). Nested objects and arrays are walked with dotted names, so a flat
 * record and its nested original hash alike. Per-field hashes are FINALISED
 * and then summed: the sum makes the key independent of column order, and the
 * finaliser is what stops a +1 in one figure cancelling a -1 in another
 * (measured on Oakland's Form 460 summary: 83,609 keys for 97,258 distinct
 * records without it). */
/* `ex` is a '-'-separated list of field names left out of the hash, matched
 * against a field's LAST dotted segment case-insensitively, as hp_flat_get
 * matches ("" leaves nothing out). It is for `$record-A-B`: an upstream whose
 * "id" is minted per REQUEST rather than per row — on BfG's ArcGIS query
 * layers ESRI_OID differs between two identical requests (418 of 1,000 shared,
 * the records themselves identical, measured 2026-12-02), so a key including
 * it re-keys the layer every run. */
static inline int jo_record_key_excluded(const char *name, const char *ex) {
  if (!ex || !*ex) return 0;
  const char *seg = strrchr(name, '.');
  seg = seg ? seg + 1 : name;
  size_t sl = strlen(seg);
  for (const char *e = ex; *e; ) {
    const char *ce = strchr(e, '-');
    size_t el = ce ? (size_t)(ce - e) : strlen(e);
    if (el == sl && !strncasecmp(e, seg, el)) return 1;
    e = ce ? ce + 1 : e + el;
  }
  return 0;
}

static inline void jo_record_key_walk(const cJSON *v, const char *name,
                                      unsigned long long *h, int *present,
                                      const char *ex) {
  if (!v) return;
  if (cJSON_IsObject(v) || cJSON_IsArray(v)) {
    int idx = 0;
    for (const cJSON *c = v->child; c; c = c->next, idx++) {
      char sub[512], num[24];
      const char *leaf = c->string;
      if (!leaf) { snprintf(num, sizeof num, "%d", idx); leaf = num; }
      if (!*name && (leaf[0] == ':' || leaf[0] == '_')) continue;
      snprintf(sub, sizeof sub, "%s%s%s", name, *name ? "." : "", leaf);
      if (!strncmp(sub, "detail.", 7) || !strcmp(sub, "detail")) continue;
      jo_record_key_walk(c, sub, h, present, ex);
    }
    return;
  }
  char buf[64];
  const char *val = NULL;
  if (cJSON_IsString(v)) val = v->valuestring && v->valuestring[0] ? v->valuestring : NULL;
  else if (cJSON_IsNumber(v)) {
    double d = v->valuedouble;
    if (d >= -9.2e18 && d < 9.2e18 && d == (double)(long long)d)
      snprintf(buf, sizeof buf, "%lld", (long long)d);
    else
      snprintf(buf, sizeof buf, "%.10g", d);
    val = buf;
  } else if (cJSON_IsBool(v)) val = cJSON_IsTrue(v) ? "true" : "false";
  if (!val || !*val) return;
  if (jo_record_key_excluded(name, ex)) return;
  (*present)++;
  unsigned long long fh = 1469598103934665603ULL;
  for (const unsigned char *c = (const unsigned char *)name; *c; c++) { fh ^= *c; fh *= 1099511628211ULL; }
  fh ^= 0x1f; fh *= 1099511628211ULL;
  for (const unsigned char *c = (const unsigned char *)val; *c; c++) { fh ^= *c; fh *= 1099511628211ULL; }
  fh ^= fh >> 30; fh *= 0xbf58476d1ce4e5b9ULL;
  fh ^= fh >> 27; fh *= 0x94d049bb133111ebULL;
  fh ^= fh >> 31;
  *h += fh;
}

/* Writes "r:<16 hex>" into `out`; returns 0 when the record has no field to
 * hash (the caller then falls back as for any unmatched key). */
static inline int jo_record_key_ex(const cJSON *rec, char *out, size_t cap,
                                   const char *ex) {
  unsigned long long h = 0; int present = 0;
  jo_record_key_walk(rec, "", &h, &present, ex);
  if (!present) return 0;
  snprintf(out, cap, "r:%016llx", h);
  return 1;
}
static inline int jo_record_key(const cJSON *rec, char *out, size_t cap) {
  return jo_record_key_ex(rec, out, cap, "");
}

#endif /* JO_CORE_H */
