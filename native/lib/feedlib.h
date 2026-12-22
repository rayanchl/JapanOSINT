/* lib/feedlib.h — shared source toolkit. P4: HTTP-GET-JSON. RSS/Atom, GTFS-RT
 * (protobuf-c), HTML scrape, CSV are added here as P5 waves need them — each
 * source.c stays tiny by leaning on this. */
#ifndef JO_FEEDLIB_H
#define JO_FEEDLIB_H
#include <string.h>
#include "../third_party/cJSON.h"
#include "../core/httpclient.h"

/* GET url, parse JSON. Returns cJSON* (caller cJSON_Delete) or NULL. */
cJSON *feed_get_json(http_client *http, const char *url, int timeout_ms);

/* Like feed_get_json but with extra request headers (NULL-terminated array of
 * "Key: value" strings, or NULL). For API-key'd JSON endpoints. */
cJSON *feed_get_json_h(http_client *http, const char *url,
                       const char *const *headers, int timeout_ms);

/* What this thread's most recent feed_get_json / feed_get_json_h /
 * feed_post_json call met, for a caller that got NULL back and must say WHY:
 * the HTTP status, FEED_ST_TRANSPORT when the exchange never completed, or
 * FEED_ST_UNPARSED for a 2xx whose body was not JSON. FEED_ST_UNKNOWN after
 * feed_last_json_status_reset() until one of those calls records something,
 * so a page walker whose fetch callback does not go through them can tell
 * "unknown" from a real status. Per thread: collectors run concurrently. */
#define FEED_ST_UNKNOWN   (-1L)
#define FEED_ST_TRANSPORT   0L
#define FEED_ST_UNPARSED  (-2L)
/* The upstream answered HTTP 404 with its OWN "nothing matched" wording — an
 * honest empty, not a refusal (see feed_status_body_is_declared_empty below).
 * A 204 is NOT folded into this code: it is unambiguous by itself, and an
 * existing caller (collectors/sources/geohazard_extra.c) already keys on the
 * raw 204, so it is still reported as 204. Ask feed_status_declared_empty()
 * rather than comparing against either value. Added 2026-11-07. */
#define FEED_ST_DECLARED_EMPTY (-3L)
long feed_last_json_status(void);
void feed_last_json_status_reset(void);
/* "HTTP 304", "a transport failure", "an HTTP 200 whose body was not JSON",
 * "an unrecorded failure" — the words a truncation notice uses for `st`. */
void feed_status_describe(long st, char *out, size_t cap);

/* THE UPSTREAM'S OWN "NOTHING MATCHED", as one rule for every engine.
 *
 * FDSN's `nodata` parameter names the status a service must use for an empty
 * result, and every FDSN row in this tree passes `nodata=404`: those rows ASK
 * to be told "nothing" with a 404. lib/hpengine.c has read that as an honest
 * empty since 2026-10-20 (hp_status_is_declared_empty, hptest 46-46d), but
 * feed_get_json_h() returned NULL for it, so jsonlist_emit_paged(),
 * geojson_emit_paged() and pw_walk() returned -1 and a quiet FDSN window on a
 * VJSON/VGEO row filed a fetch-failure — the very confusion that notice exists
 * to prevent, in the engines that never got the fix. Found 2026-11-07 by an
 * audit that read every copy of the decision.
 *
 * The rule is hpengine's, byte for byte, and so are its controls: a 204 is
 * empty by definition; a 404 is empty ONLY when its BODY carries the
 * service's no-data wording ("no matching", "no data available",
 * case-insensitive). `ws.icgc.cat` answers its empty event query that way and
 * answers the identical query with 204 when `nodata` is not forced.
 * `eida.koeri.boun.edu.tr` answers the SAME 404 to the same row with "The
 * requested resource does not exist on this server" — a node that does not run
 * the service — and that must stay a failure, which is why the status alone
 * and the row's URL are never the discriminator.
 *
 * static inline, in the header, so lib/hpengine.c can share it without a link
 * dependency on this file (hptest links hpengine.c without feedlib.c). */
static inline int feed_ci_contains(const char *hay, const char *needle) {
  if (!hay || !needle || !*needle) return 0;
  for (; *hay; hay++) {
    const char *h = hay, *n = needle;
    while (*h && *n) {
      char a = *h, b = *n;
      if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
      if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
      if (a != b) break;
      h++; n++;
    }
    if (!*n) return 1;
  }
  return 0;
}
/* Is this body an HTML DOCUMENT? It must BEGIN with markup (after a BOM and
 * white space) and name html in its first 2 KB — "contains <html somewhere" read
 * a CSV cell as a page (hptest 58f). THE one definition: lib/jocore.h's
 * jo_body_is_html and lib/hpengine.c's hp_body_is_html both delegate here,
 * because jocore.h includes this header and not the other way round.
 *
 * THE ROOT ELEMENT DECIDES WHEN IT CAN BE READ (2026-12-22). An XML document
 * whose root is not <html> is not a page, whatever its content carries: the
 * Scripps local-TV feeds (www.wxyz.com/news/local-news.rss and 31 sister
 * stations, batch 94) open `<?xml …?><rss …><channel>` and put each item's
 * Facebook Instant Articles markup, `<![CDATA[<html lang="en"> <head> …`, in
 * <content:encoded> — 17 lines into the body, inside the first 2 KB. The
 * substring test read that as an HTML page and the engine refused 30 real
 * items as "the body is an HTML document, not a XML feed", while curl and the
 * probe (which wants <body> too) read the RSS. So the prolog — XML
 * declaration, processing instructions, comments, a doctype — is walked
 * first: an html doctype or an <html> root is a page; an XML declaration
 * followed by another root, or an rss / feed / rdf:RDF root, is not (hptest
 * 58h). Anything else (a page opening with <meta> or <script> before its
 * <html>, a prolog longer than the sniff) keeps the substring test. */
#define FEED_HTML_SNIFF 2048
static inline int feed_name_is(const char *p, const char *name) {
  size_t i = 0;
  for (; name[i]; i++) {
    char a = p[i];
    if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
    if (a != name[i]) return 0;
  }
  char e = p[i];          /* the name must END here: <htmlx> is not <html> */
  return e == 0 || e == '>' || e == '/' || e == ' ' || e == '\t' || e == '\r' || e == '\n';
}
static inline int feed_body_is_html(const char *body) {
  if (!body) return 0;
  const unsigned char *p = (const unsigned char *)body;
  if (p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) p += 3;       /* UTF-8 BOM */
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == '\f' || *p == '\v') p++;
  if (*p != '<') return 0;
  char head[FEED_HTML_SNIFF + 1];
  size_t n = 0;
  while (n < FEED_HTML_SNIFF && p[n]) { head[n] = (char)p[n]; n++; }
  head[n] = 0;
  /* Walk the prolog to the root element (see above). */
  const char *q = head;
  int xml_decl = 0;
  for (;;) {
    while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n' || *q == '\f' || *q == '\v') q++;
    if (q[0] != '<') break;
    if (q[1] == '?') {                                  /* <?xml …?>, a PI */
      if (!strncmp(q, "<?xml", 5) && (q[5] == ' ' || q[5] == '?' || q[5] == '\t' ||
                                      q[5] == '\r' || q[5] == '\n')) xml_decl = 1;
      const char *e = strstr(q + 2, "?>");
      if (!e) { q = NULL; break; }
      q = e + 2;
    } else if (!strncmp(q, "<!--", 4)) {               /* a comment */
      const char *e = strstr(q + 4, "-->");
      if (!e) { q = NULL; break; }
      q = e + 3;
    } else if (q[1] == '!') {                           /* <!DOCTYPE …> */
      if (feed_name_is(q + 2, "doctype")) {
        const char *d = q + 9;
        while (*d == ' ' || *d == '\t' || *d == '\r' || *d == '\n') d++;
        if (feed_name_is(d, "html")) return 1;
      }
      const char *e = strchr(q + 2, '>');
      if (!e) { q = NULL; break; }
      q = e + 1;
    } else {                                            /* the root element */
      if (feed_name_is(q + 1, "html")) return 1;
      if (xml_decl || feed_name_is(q + 1, "rss") || feed_name_is(q + 1, "feed") ||
          feed_name_is(q + 1, "rdf:rdf"))
        return 0;
      break;
    }
  }
  return feed_ci_contains(head, "<!doctype html") || feed_ci_contains(head, "<html");
}
static inline int feed_status_body_is_declared_empty(long status, const char *body) {
  if (status == 204) return 1;                  /* no content, by definition */
  if (status != 404 || !body) return 0;
  /* A PAGE is not a no-data reply (2026-11-05, from main's copy of this rule):
   * `JO47_IT_AUSL_MO`'s feed answers 404 with 604,031 bytes of a React page
   * whose bundled block-editor translations contain "No matching blocks", and
   * the phrase test filed a dead feed as a healthy empty. A service's own
   * "nothing matched" is a short message, never an HTML document. */
  if (feed_body_is_html(body)) return 0;
  /* "no matches found": openFDA's own wording — every api.fda.gov search
   * that matches nothing answers 404 {"error":{"code":"NOT_FOUND","message":
   * "No matches found!"}} (measured 2026-12-06, hptest 46g). */
  return feed_ci_contains(body, "no matching") ||
         feed_ci_contains(body, "no data available") ||
         feed_ci_contains(body, "no matches found");
}
/* Is a status recorded by feed_last_json_status() an honest empty? */
static inline int feed_status_declared_empty(long st) {
  return st == 204 || st == FEED_ST_DECLARED_EMPTY;
}

/* The body of this thread's most recent feed_get_text
 * call WHEN THAT CALL WAS REFUSED (non-2xx), else NULL. Bounded at 64 KB,
 * owned by the library, valid until this thread's next text fetch. It exists
 * for one question — did the refusal say the service is in maintenance
 * (jo_body_says_maintenance, lib/jocore.h), whose remedy is to wait — and is
 * deliberately NOT returned as data: a refused body is never a record. */
const char *feed_last_failed_body(void);

/* TEST SEAM: record an outcome as if a fetch on this thread had met it, so a
 * unit test can exercise a reader of the two accessors above without a server.
 * No collector calls it. */
void feed_test_set_last(long status, const char *failed_body);

/* GET url, return raw body (malloc'd, caller frees) or NULL.
 *
 * Since 2026-11-16 the text path records its outcome in the SAME per-thread
 * slot the JSON calls use, so after a NULL a caller can ask
 * feed_last_json_status() for the HTTP status (or FEED_ST_TRANSPORT) and
 * feed_last_failed_body() for what a non-2xx answer SAID. FEED_ST_UNPARSED is
 * never set here: text has no parse. */
char *feed_get_text(http_client *http, const char *url, int timeout_ms);


/* POST `body` to url with extra headers (NULL-terminated "K: v" array, set
 * Content-Type there), parse JSON reply. cJSON* (caller cJSON_Delete) or
 * NULL. Backs the POST+JSON-body collectors (osv-dev, quake360-jp, …). */
cJSON *feed_post_json(http_client *http, const char *url, const char *body,
                      const char *const *headers, int timeout_ms);

/* Port of intelHelpers.intelHashKey: sha1( for each non-null part: part,"|" )
 * → first 20 hex chars into out (>=21 bytes). NULL parts skipped. */
void feed_hash_key(char *out21, const char *const *parts, int n);

/* The other joined-SHA-1 shape: separator only BETWEEN parts, full 40 hex
 * chars into out (>=41 bytes). station_clusterer's cluster_uid hashes
 * member_uids.join('|'), which is a different input string from
 * feed_hash_key's trailing-pipe form — the two are not interchangeable. */
void feed_hash_join(char *out41, const char *const *parts, int n);

/* Is `url`'s host under .jp? The one gate on "read a non-UTF-8 body as
 * Shift_JIS". Exported (rather than static in feedlib.c) because jocore.h's
 * jo_get() has the identical decision to make for 133 collectors, and two
 * copies of a host test is how the two answers drift. Port, userinfo, path and
 * query are all handled; `something.jp.evil.com` is NOT a match. */
int feed_url_host_is_jp(const char *url);

#endif
