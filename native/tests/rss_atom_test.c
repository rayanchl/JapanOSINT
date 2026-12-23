/* tests/rss_atom_test.c — lib/rss_atom.c's guarantees, offline.
 *
 * WHAT IS BEING PROTECTED, and why this file exists at all.
 *
 * `rss_collect()` returns the number of items it emitted, and the scheduler
 * reads a non-negative return as success. So a feed URL that has stopped being
 * a feed reports `rc=0 records=0 stored=0` — byte for byte what a newspaper
 * that published nothing today looks like. Measured 2026-10-23 from the
 * registry sweep's EMITS_NOTHING column: `fijitimes.com.fj/feed/` answers HTTP
 * 200 with `text/html` and 128,800 bytes of the site's HOMEPAGE, and
 * nation-thailand, daily-mirror-lk and cyb-cybereason do the same with 107 KB,
 * 70 KB and 106 KB. Four national press feeds, dead, and nothing anywhere said
 * so — house rule 1's invisible nothing, after the zero-byte body and the
 * refused fetch.
 *
 * The rule added for it is narrow on purpose and these fixtures are what pin
 * that: it fires ONLY when the parse found no items, and a body carrying
 * `<item` or `<entry` is a feed whatever its root is called, so no run that
 * emitted a record can be affected and no feed this parser handles is failed.
 *
 * It is a standalone target (`make rsstest`) rather than a tests/unit/ file for
 * the reason hpengine_test.c is: `tests/unit/run.sh` links every object, so a
 * test there cannot stub http_request without a duplicate symbol.
 */
#include "../lib/rss_atom.h"
#include "../lib/feedlib.h"
#include "../core/httpclient.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0;
static void ok(int cond, const char *what) {
  printf("  %s  %s\n", cond ? "ok  " : "FAIL", what);
  if (!cond) g_fail++;
}

/* ── stub HTTP: one fixture body, served to every request ───────────────── */
static const char *g_body = NULL;
static long        g_status = 200;

int http_request(http_client *c, const char *method, const char *url,
                 const char *const *headers, const char *body, size_t body_len,
                 int timeout_ms, int retries, http_response *out) {
  (void)c; (void)method; (void)url; (void)headers; (void)body; (void)body_len;
  (void)timeout_ms; (void)retries;
  out->status = g_status;
  if (!g_body) { out->body = NULL; out->body_len = 0; return 0; }
  out->body_len = strlen(g_body);
  out->body = malloc(out->body_len + 1);
  memcpy(out->body, g_body, out->body_len + 1);
  return 0;
}
void http_response_free(http_response *r) { if (r) { free(r->body); r->body = NULL; } }
int http_last_transport_error(void) { return HTTP_TE_NONE; }
int http_last_tls_cause(void) { return HTTP_TLS_NONE; }
const char *http_last_effective_host(void) { return ""; }
const char *http_credential_refusal(void) { return NULL; }
void http_credential_refusal_reset(void) {}
int http_last_body_over(void) { return 0; }
const char *http_tls_cause_label(int cause) { (void)cause; return ""; }
const char *http_tls_cause_remedy(int cause) { (void)cause; return ""; }
/* lib/hpengine.c's fetch-failure record names the TLS cause by its short name
 * too (core/httpclient.h); not exercised here, stubbed like the two above. */
const char *http_tls_cause_name(int cause) { (void)cause; return ""; }
/* lib/feedlib.c and lib/hpengine.c are on the link line (rss_atom.c calls
 * feed_url_host_is_jp and hp_xml_decode), and they reach the rest of the HTTP
 * client and the registry. None of that is exercised here — every fetch in this
 * test goes through the http_request above — so they are stubbed rather than
 * dragged in, exactly as tests/hpengine_test.c stubs the same two. */
http_client *http_client_new(void) { return NULL; }
void http_client_free(http_client *c) { (void)c; }
/* lib/hpengine.c's `session=1` / `form_url` rows (core/httpclient.h); no
 * row here declares one, so these are never reached. */
http_client *http_client_new_session(void) { return NULL; }
void http_client_absorb(http_client *dst, const http_client *src) { (void)dst; (void)src; }
const char *url_override_apply(const char *url) { return url; }
/* The per-host agent table (core/host_agents.def) is a property of the real
 * client; what goes on the wire is not what this test is about. */
const char *http_ua_override(const char *url) { (void)url; return NULL; }
void registry_add(const source_def *d) { (void)d; }

/* ── a sink that counts ─────────────────────────────────────────────────── */
static int g_emitted = 0;
static char g_last_rtype[64];
static char g_link[256], g_desc[256], g_pub[64], g_rk[256], g_pubprops[256];
static int g_notices = 0;
static int emit_count(intel_sink *s, const intel_item *it) {
  (void)s;
  if (it->record_type && strstr(it->record_type, "notice")) { g_notices++; return 0; }
  snprintf(g_link, sizeof g_link, "%s", it->link ? it->link : "(null)");
  snprintf(g_desc, sizeof g_desc, "%s", it->body ? it->body : "(null)");
  snprintf(g_pub, sizeof g_pub, "%s", it->published_at ? it->published_at : "(null)");
  snprintf(g_rk, sizeof g_rk, "%s", it->remote_key ? it->remote_key : "(null)");
  snprintf(g_pubprops, sizeof g_pubprops, "%s", it->properties_json ? it->properties_json : "");
  g_emitted++;
  snprintf(g_last_rtype, sizeof g_last_rtype, "%s",
           it->record_type ? it->record_type : "");
  return 0;
}

static int run(const char *body, long status) {
  g_body = body; g_status = status; g_emitted = 0; g_last_rtype[0] = 0; g_notices = 0;
  intel_sink sink = { .ctx = NULL, .emit = emit_count };
  source_ctx ctx = { 0 };
  ctx.source_id = "RSS_TEST";
  return rss_collect(&ctx, &sink, "https://feed.example/rss", "en", "[]");
}

#define RSS_TWO \
  "<?xml version=\"1.0\"?><rss version=\"2.0\"><channel>" \
  "<title>Example</title>" \
  "<item><title>One</title><link>https://e.example/1</link>" \
  "<guid>g1</guid><pubDate>Tue, 21 Oct 2025 07:28:00 GMT</pubDate></item>" \
  "<item><title>Two</title><link>https://e.example/2</link>" \
  "<guid>g2</guid><pubDate>Tue, 21 Oct 2025 08:28:00 GMT</pubDate></item>" \
  "</channel></rss>"

/* The real thing, trimmed: what fijitimes.com.fj/feed/ served on 2026-10-23. */
#define HTML_HOMEPAGE \
  "<!DOCTYPE html>\n<html lang=\"en-US\">\n<head>\n\t<meta charset=\"UTF-8\" />\n" \
  "<title>The Fiji Times</title></head><body><div class=\"site\">" \
  "<a href=\"/\">Home</a><a href=\"/news/\">News</a></body></html>"

int main(void) {
  int rc;

  /* 1. The control: a feed with items is unaffected by any of this. */
  rc = run(RSS_TWO, 200);
  ok(rc == 2 && g_emitted == 2, "1: a feed with two items emits two");

  /* 2. A VALID feed that happens to be empty is an HONEST EMPTY and must stay
   *    one. This is the fixture that keeps the new rule narrow: without it the
   *    rule could be "zero items is a failure", which would put a notice on
   *    every quiet feed in the fleet. */
  rc = run("<?xml version=\"1.0\"?><rss version=\"2.0\"><channel>"
           "<title>Quiet</title></channel></rss>", 200);
  ok(rc == 0 && g_emitted == 0, "2: a valid feed with no items is an empty, not a failure");

  /* 2b. …and the same for Atom and RSS 1.0, whose roots are different words. */
  rc = run("<?xml version=\"1.0\"?><feed xmlns=\"http://www.w3.org/2005/Atom\">"
           "<title>Quiet</title></feed>", 200);
  ok(rc == 0, "2b: an empty Atom feed is an empty, not a failure");
  rc = run("<?xml version=\"1.0\"?><rdf:RDF xmlns:rdf=\"x\"><channel/></rdf:RDF>", 200);
  ok(rc == 0, "2b: an empty RSS 1.0 document is an empty, not a failure");

  /* 3. THE FINDING. A 200 carrying the site's HTML homepage is a dead feed
   *    path, not a quiet publisher, and it must not read as success. */
  rc = run(HTML_HOMEPAGE, 200);
  ok(rc == -1, "3: a 200 serving an HTML page is a failed fetch, not an empty feed");

  /* 3b. And a 200 carrying something that is neither — JSON, a plain-text
   *     error — is also not a feed this parser can read. */
  rc = run("{\"error\":\"feed retired\",\"see\":\"/api/v2\"}", 200);
  ok(rc == -1, "3b: a 200 serving JSON is a failed fetch too");

  /* 4. THE ESCAPE HATCH. A document whose ROOT this parser does not recognise
   *    but which carries entries IS a feed, and must not be failed — the
   *    parser's own vocabulary decides, not a list of root names. A namespaced
   *    root is the case that matters, since `<atom:feed` still contains
   *    "<feed"; this uses a root that shares nothing with the list. */
  rc = run("<?xml version=\"1.0\"?><nitf:channel xmlns:nitf=\"x\">"
           "<item><title>Still an item</title><guid>g9</guid></item>"
           "</nitf:channel>", 200);
  ok(rc >= 0, "4: a document carrying <item> is a feed whatever its root is called");

  /* 5. The two cases that already failed before this change, re-pinned so the
   *    new branch cannot have swallowed them. */
  rc = run(NULL, 202);
  ok(rc == -1, "5: a 2xx with a zero-byte body is a failed fetch (europarl's WAF)");
  rc = run(RSS_TWO, 404);
  ok(rc == -1, "5: a non-2xx is a failed fetch");

  /* 6. lib/feedlib.c, which this test links for real: THE UPSTREAM'S OWN
   *    "NOTHING MATCHED" is recorded as such (2026-11-07), so jsonlist's,
   *    geojson's and pagewalk's walks can return the honest empty hpengine
   *    already returns. Both halves are FDSN's, measured 2026-10-20: ICGC's
   *    empty event query with `nodata=404`, and KOERI's 404 for a service it
   *    does not run — which must stay a failure. tests/pagewalk_test.c pins
   *    what the three walkers then do with the status. */
  {
    g_body = "Error 404: No data available for request.\n"; g_status = 404;
    cJSON *j = feed_get_json(NULL, "https://ws.example/fdsnws/event/1/query?nodata=404", 1000);
    ok(j == NULL && feed_last_json_status() == FEED_ST_DECLARED_EMPTY,
       "6: a 404 carrying the service's no-data wording is recorded as an empty");
    g_body = "The requested resource does not exist on this server"; g_status = 404;
    j = feed_get_json(NULL, "https://eida.example/fdsnws/event/1/query?nodata=404", 1000);
    ok(j == NULL && feed_last_json_status() == 404,
       "6: KOERI's 404 (no such service) is still a 404 — a failure");
    g_body = NULL; g_status = 204;
    j = feed_get_json(NULL, "https://ws.example/fdsnws/event/1/query", 1000);
    ok(j == NULL && feed_last_json_status() == 204 &&
       feed_status_declared_empty(feed_last_json_status()),
       "6: a 204 keeps its own number (geohazard_extra.c keys on it) and reads empty");
  }

  /* 7. csv_decode_sjis reads CP932, through the feedlib path that reaches it
   *    (2026-11-07). glibc's strict SHIFT_JIS rejects 0x87 0x40 (①), and the
   *    decode fails closed, so the whole body came back as mojibake — the
   *    machi.to case hpengine had already fixed in its own copy. It also read
   *    0x5C as ¥ and 0x7E as ‾, turning JSON escapes and URL tildes into
   *    symbols. Measured with iconv(1) the same day. */
  {
    g_body = "\x87\x40\x93\xfa\x96\x7b a~b\\c"; g_status = 200;
    char *t = feed_get_text(NULL, "https://www.example.go.jp/list.csv", 1000);
    ok(t && !strcmp(t, "\xe2\x91\xa0\xe6\x97\xa5\xe6\x9c\xac a~b\\c"),
       "7: a .jp body with a NEC-extension ① decodes, and keeps ~ and \\ ASCII");
    free(t);
  }


  /* LIB-05. The unprefixed element wins; a foreign-namespace element that
   * shares a local name, and a self-closing one, are not the item's own. */
  rc = run("<rss><channel><item><atom:link rel=\"self\" href=\"http://x/self\"/>"
           "<title>T</title><link>http://real/1</link>"
           "<media:description>MEDIA</media:description><description>REAL</description>"
           "</item></channel></rss>", 200);
  ok(rc == 1 && !strcmp(g_link, "http://real/1") && !strcmp(g_desc, "REAL") &&
     !strcmp(g_rk, "http://real/1"),
     "LIB-05: unprefixed <link>/<description> win over <atom:link/> and <media:description>");
  rc = run("<rss><channel><item><title>T2</title><dc:date>2026-01-02T03:04:05Z</dc:date>"
           "<link>http://real/2</link></item></channel></rss>", 200);
  ok(rc == 1 && !strcmp(g_pub, "2026-01-02T03:04:05Z"),
     "LIB-05 control: a prefixed element is still used when no unprefixed one exists");

  /* LIB-15. Items with no guid, link or title are disclosed, not silently dropped. */
  rc = run("<rss><channel><item><description>only a body</description></item>"
           "<item><title>kept</title><link>http://real/3</link></item></channel></rss>", 200);
  ok(rc == 1 && g_notices == 1, "LIB-15: one item skipped for having no key -> one notice");
  rc = run(RSS_TWO, 200);
  ok(rc == 2 && g_notices == 0, "LIB-15 control: a feed with no skipped item files no notice");

  /* LIB-15b. A date that is not a date is not written into published_at. */
  rc = run("<rss><channel><item><title>bad</title><link>http://real/4</link>"
           "<pubDate>Tue, 21 Oct 2025 07:99:99 GMT</pubDate></item></channel></rss>", 200);
  ok(rc == 1 && !strcmp(g_pub, "(null)") && strstr(g_pubprops, "published_raw"),
     "LIB-15b: mi/ss out of range -> no published_at, raw text kept in properties");
  rc = run("<rss><channel><item><title>iso</title><link>http://real/5</link>"
           "<pubDate>2026-99-99 garbage</pubDate></item></channel></rss>", 200);
  ok(rc == 1 && !strcmp(g_pub, "(null)"), "LIB-15b: a bogus 'dddd-' string is not passed through");

  /* Review 2026-12-13. An ISO date with an offset is stored in UTC "Z"
   * (owner: UTC everywhere); one already in Z, or with no zone, as written. */
  rc = run("<rss><channel><item><title>tz</title><link>http://real/6</link>"
           "<pubDate>2026-01-01T08:00:00+09:00</pubDate></item></channel></rss>", 200);
  ok(rc == 1 && !strcmp(g_pub, "2025-12-31T23:00:00Z"), "ISO +09:00 is converted to UTC Z");
  rc = run("<rss><channel><item><title>tz2</title><link>http://real/7</link>"
           "<pubDate>2026-03-01T01:30:00.250-0500</pubDate></item></channel></rss>", 200);
  ok(rc == 1 && !strcmp(g_pub, "2026-03-01T06:30:00Z"), "ISO -0500 with fraction is converted to UTC Z");
  rc = run("<rss><channel><item><title>tz3</title><link>http://real/8</link>"
           "<pubDate>2026-01-01T08:00:00Z</pubDate></item></channel></rss>", 200);
  ok(rc == 1 && !strcmp(g_pub, "2026-01-01T08:00:00Z"), "ISO Z is kept as written");
  /* An item that opens and never closes is disclosed, not a quiet stop. */
  rc = run("<rss><channel><item><title>a</title><link>http://real/9</link></item>"
           "<item><title>cut</title><link>http://real/10</link>", 200);
  ok(rc == 1 && g_notices == 1, "an unclosed <item> files a truncation notice");
  printf(g_fail ? "\n%d FAILURES\n" : "\nall passed\n", g_fail);
  return g_fail ? 1 : 0;
}
