#include "jsonbig.h"   /* exact integers beyond 2^53 */
#include "feedlib.h"
#include "csv.h"           /* csv_is_utf8 / csv_decode_sjis */
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* EVP rather than SHA1_Init/Update/Final: those are deprecated in OpenSSL 3.0.
 * The digest is byte-identical — same algorithm, same bytes, same order — and
 * that identity is the whole constraint here: this value is the dedupe/uid key
 * under which every feed record was stored, so a digest that shifted by one
 * bit would make the entire existing corpus look new and re-emit it.
 *
 * EVP can fail where SHA1_Init could not (it allocates a context), so the
 * failure path leaves an EMPTY key rather than a zeroed one. An empty uid is
 * honestly empty and visibly wrong downstream; a fabricated all-zero digest
 * would silently collide every record that hit the same failure into one. */
void feed_hash_key(char *out21, const char *const *parts, int n) {
  out21[0] = 0;
  EVP_MD_CTX *c = EVP_MD_CTX_new();
  if (!c) return;
  if (EVP_DigestInit_ex(c, EVP_sha1(), NULL) != 1) { EVP_MD_CTX_free(c); return; }
  for (int i = 0; i < n; i++) {
    if (!parts[i]) continue;
    EVP_DigestUpdate(c, parts[i], strlen(parts[i]));
    EVP_DigestUpdate(c, "|", 1);
  }
  unsigned char d[EVP_MAX_MD_SIZE]; unsigned int dl = 0;
  int ok = EVP_DigestFinal_ex(c, d, &dl) == 1;
  EVP_MD_CTX_free(c);
  if (!ok) return;
  for (int i = 0; i < 10; i++) sprintf(out21 + i*2, "%02x", d[i]);
  out21[20] = 0;
}

/* Is `url` on a Japanese host? Used to decide whether a body that is not valid
 * UTF-8 should be read as Shift_JIS.
 *
 * The host test is the whole point. jo_get() transcodes ANY invalid-UTF-8 body,
 * which is right for the JP-government scrapers it was written for and wrong
 * everywhere else: Latin-1 is also invalid UTF-8, and a Latin-1 byte pair like
 * `FC 72` in "Zürich" is a perfectly valid Shift_JIS sequence, so a blanket
 * transcode turns European feeds into kanji. Gating on the host fixes the real
 * defect (customs.go.jp / soumu.go.jp serve Shift_JIS with no charset header,
 * and those bytes were persisted verbatim into TEXT columns and their FTS
 * mirror) without inventing a new one for the ~700 non-JP feeds. */
int feed_url_host_is_jp(const char *url) {
  if (!url) return 0;
  const char *h = strstr(url, "://");
  h = h ? h + 3 : url;
  /* userinfo: "user.jp@evil.com" must resolve to evil.com, not to .jp */
  const char *scan = h, *at = NULL;
  while (*scan && *scan != '/' && *scan != '?' && *scan != '#') {
    if (*scan == '@') at = scan;
    scan++;
  }
  if (at) h = at + 1;
  const char *end = h;
  while (*end && *end != '/' && *end != '?' && *end != '#' && *end != ':') end++;
  size_t n = (size_t)(end - h);
  /* Case-insensitive: a host is case-insensitive by definition, and "…GO.JP"
   * appears in hand-written collector URLs. A byte compare here would fail
   * open on exactly the hosts this gate exists for. */
  return n >= 3 && end[-3] == '.' &&
         (end[-2] == 'j' || end[-2] == 'J') &&
         (end[-1] == 'p' || end[-1] == 'P');
}

/* See feed_last_json_status() in feedlib.h. Declared here, above the text
 * path, because since 2026-11-16 the text path records into it too. */
static _Thread_local long g_feed_json_status = FEED_ST_UNKNOWN;

/* The body of this thread's last REFUSED text fetch, bounded. A maintenance
 * page is a few hundred bytes (FINMAC 7,249, gbank 160, JAIRO 690), so the
 * bound keeps the notice and drops a half-megabyte React 404 page's tail,
 * which no phrase test should be reading anyway. */
#define FEED_FAILED_BODY_CAP 65536
static _Thread_local char *g_feed_failed_body = NULL;

const char *feed_last_failed_body(void) { return g_feed_failed_body; }

static void feed_note_text(int rc, const http_response *r) {
  free(g_feed_failed_body);
  g_feed_failed_body = NULL;
  if (rc != 0) { g_feed_json_status = FEED_ST_TRANSPORT; return; }
  g_feed_json_status = r->status;
  if ((r->status < 200 || r->status >= 300) && r->body && r->body[0]) {
    size_t n = strlen(r->body);
    if (n > FEED_FAILED_BODY_CAP) n = FEED_FAILED_BODY_CAP;
    g_feed_failed_body = malloc(n + 1);
    if (g_feed_failed_body) {
      memcpy(g_feed_failed_body, r->body, n);
      g_feed_failed_body[n] = 0;
    }
  }
}

char *feed_get_text_max(http_client *http, const char *url, int timeout_ms,
                        size_t max_body) {
  int own = 0;
  if (!http) { http = http_client_new(); own = 1; }
  http_response r = {0};
  /* No explicit UA header: httpclient sets JO_USER_AGENT on every request, so
   * overriding here only made this path differ from feed_get_json's — and the
   * string it used, "(+https://github.com)", was a placeholder that points at
   * nothing, which is worse than the shared one for any host that checks. */
  int rc = http_request_max(http, "GET", url, NULL, NULL, 0,
                            timeout_ms > 0 ? timeout_ms : 15000, 2,
                            max_body, &r);
  char *body = NULL;
  if (rc == 0 && r.status >= 200 && r.status < 300 && r.body) {
    size_t n = strlen(r.body);
    /* Only when the host is Japanese AND the bytes are not already UTF-8.
     * csv_decode_sjis fails closed (returns a verbatim copy) if the body is
     * not decodable Shift_JIS, so a JP host serving something else is safe. */
    if (n && feed_url_host_is_jp(url) && !csv_is_utf8(r.body, n))
      body = csv_decode_sjis(r.body, n);
    if (!body) body = strdup(r.body);
  }
  /* The text path recorded NOTHING until 2026-11-16: a NULL return was all a
   * bespoke collector could ever know, so a maintenance 503 (JAIRO's 690
   * bytes, whose remedy is WAIT) read exactly like a moved endpoint. */
  feed_note_text(rc, &r);
  http_response_free(&r);
  if (own) http_client_free(http);
  return body;
}

/* One implementation: this was a second copy of the function above, differing
 * only in the ceiling it passed (0 = the default, which is what
 * http_request() itself passes). */
char *feed_get_text(http_client *http, const char *url, int timeout_ms) {
  return feed_get_text_max(http, url, timeout_ms, 0);
}

/* See feed_last_json_status() in feedlib.h. */
long feed_last_json_status(void) { return g_feed_json_status; }
void feed_last_json_status_reset(void) {
  g_feed_json_status = FEED_ST_UNKNOWN;
  /* The refused body belongs to the status it came with: a reset that kept it
   * would let the scheduler read LAST run's maintenance page into this run's
   * disclosure. */
  free(g_feed_failed_body);
  g_feed_failed_body = NULL;
}

void feed_test_set_last(long status, const char *failed_body) {
  free(g_feed_failed_body);
  g_feed_failed_body = failed_body ? strdup(failed_body) : NULL;
  g_feed_json_status = status;
}

void feed_status_describe(long st, char *out, size_t cap) {
  if (!out || !cap) return;
  if (st == FEED_ST_TRANSPORT)      snprintf(out, cap, "a transport failure");
  else if (st == FEED_ST_UNPARSED)  snprintf(out, cap, "an HTTP 2xx whose body was not JSON");
  else if (st == FEED_ST_DECLARED_EMPTY)
    snprintf(out, cap, "HTTP 404 with the upstream's own no-data wording (an empty result)");
  else if (st > 0)                  snprintf(out, cap, "HTTP %ld", st);
  else                              snprintf(out, cap, "an unrecorded failure");
}

/* The outcome of one JSON exchange, for feed_last_json_status(). */
static void feed_note_status(int rc, const http_response *r, const cJSON *parsed) {
  if (rc != 0) g_feed_json_status = FEED_ST_TRANSPORT;
  else if (r->status >= 200 && r->status < 300 && r->body && !parsed)
    g_feed_json_status = FEED_ST_UNPARSED;
  /* A 404 carrying the service's own no-data wording is an honest empty and
   * is recorded as such, so a page walker can tell it from a refusal (see
   * feed_status_body_is_declared_empty in feedlib.h). A 204 keeps its own
   * number — that predicate's comment says why. */
  else if (r->status == 404 && feed_status_body_is_declared_empty(404, r->body))
    g_feed_json_status = FEED_ST_DECLARED_EMPTY;
  else g_feed_json_status = r->status;
}

cJSON *feed_get_json_h(http_client *http, const char *url,
                       const char *const *headers, int timeout_ms) {
  int own = 0;
  if (!http) { http = http_client_new(); own = 1; }
  http_response r = {0};
  int rc = http_request(http, "GET", url, headers, NULL, 0,
                        timeout_ms > 0 ? timeout_ms : 20000, 2, &r);
  cJSON *j = NULL;
  if (rc == 0 && r.status >= 200 && r.status < 300 && r.body) {
    /* Same gate feed_get_text() and jo_get() apply, missing here until now: a
     * .jp host answering with a body that is not valid UTF-8 is read as
     * Shift_JIS BEFORE the parse. Without it, a JSON document served as raw
     * SJIS either fails to parse outright (an SJIS lead byte can land on
     * 0x5C, which cJSON then reads as an escape) or parses with mojibake
     * strings baked into it — this function is called from ~390 collector
     * files plus lib/pagewalk.c, lib/jsonlist.c and lib/geojson.c's page
     * walkers, so it is the one JSON entry point that had never carried the
     * guard every other body reader in the tree does. csv_decode_sjis fails
     * closed to a verbatim copy, so a .jp host serving something else, or an
     * already-valid-UTF-8 body, is untouched. */
    char *conv = NULL;
    if (r.body_len && feed_url_host_is_jp(url) && !csv_is_utf8(r.body, r.body_len))
      conv = csv_decode_sjis(r.body, r.body_len);
    j = jo_json_parse(conv ? conv : r.body);
    free(conv);
  }
  feed_note_status(rc, &r, j);
  http_response_free(&r);
  if (own) http_client_free(http);
  return j;
}

cJSON *feed_get_json(http_client *http, const char *url, int timeout_ms) {
  return feed_get_json_h(http, url, NULL, timeout_ms);
}

cJSON *feed_post_json(http_client *http, const char *url, const char *body,
                      const char *const *headers, int timeout_ms) {
  int own = 0;
  if (!http) { http = http_client_new(); own = 1; }
  http_response r = {0};
  int rc = http_request(http, "POST", url, headers,
                        body, body ? strlen(body) : 0,
                        timeout_ms > 0 ? timeout_ms : 20000, 2, &r);
  cJSON *j = NULL;
  if (rc == 0 && r.status >= 200 && r.status < 300 && r.body) {
    /* Same .jp/Shift_JIS gate as feed_get_json_h() above — see there. */
    char *conv = NULL;
    if (r.body_len && feed_url_host_is_jp(url) && !csv_is_utf8(r.body, r.body_len))
      conv = csv_decode_sjis(r.body, r.body_len);
    j = jo_json_parse(conv ? conv : r.body);
    free(conv);
  }
  feed_note_status(rc, &r, j);
  http_response_free(&r);
  if (own) http_client_free(http);
  return j;
}
