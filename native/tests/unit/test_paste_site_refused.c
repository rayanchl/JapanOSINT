/* tests/unit/test_paste_site_refused.c — PASTE_SITE_SEARCH: every upstream
 * refused is not "no leaks found" (2026-12-11).
 *
 * The collector fans out to psbdmp.ws, grep.app and web.archive.org's CDX and
 * returned 0 whatever happened, so three refusals read exactly like three
 * upstreams that searched and found nothing (rule 1's invisible nothing; the
 * port audit's "a refused or failed upstream returns -1, not 0 records with
 * rc 0"). Measured 2026-12-11 from this container: psbdmp.ws — the proxy
 * answers 502 (the name does not resolve), i.e. no response; grep.app — HTTP
 * 403 with a 25 KB "Vercel Security Checkpoint" page; the CDX — no
 * connection within the timeout. Those are the replies scripted below.
 *
 * feed_get_json is renamed for the collector compiled into this test, so
 * every reply is scripted by URL host and no socket is opened.
 *   1. all three refused (the recorded readings)           → -1, no record
 *   2. all three answered with nothing (their empty shapes)  → 0, no record
 *   3. two refused, the CDX answered with nothing            → 0 (an answer)
 *   4. two refused, the CDX answered with a row              → 0, one record
 *   5. psbdmp declared-empty 404, the others refused          → 0
 * 1 fails on the old code (it returned 0); 2-5 are the controls that keep a
 * real empty empty. */
#include "lib/feedlib.h"
#include "third_party/cJSON.h"
#include <string.h>

typedef struct { const char *host; long status; const char *body; } pb_reply;
static const pb_reply *g_script;
static int g_calls;

static cJSON *pbt_feed_get_json(http_client *http, const char *url, int timeout_ms) {
  (void)http; (void)timeout_ms;
  g_calls++;
  for (const pb_reply *r = g_script; r && r->host; r++) {
    if (!strstr(url, r->host)) continue;
    if (r->status == 200 && r->body) {
      cJSON *j = cJSON_Parse(r->body);
      feed_test_set_last(j ? 200 : FEED_ST_UNPARSED, NULL);
      return j;
    }
    feed_test_set_last(r->status, r->body);
    return NULL;
  }
  feed_test_set_last(FEED_ST_TRANSPORT, NULL);
  return NULL;
}
#define feed_get_json pbt_feed_get_json
#include "../../collectors/sources/pastebin_monitor.c"
#undef feed_get_json
#include "_port_audit_helpers.h"

/* the head of the page grep.app served on 2026-12-11 (HTTP 403) */
#define VERCEL_403 "<!DOCTYPE html><html lang=\"en\" data-astro-cid-4wdtffzm><head>" \
  "<meta charset=\"utf-8\"><title>Vercel Security Checkpoint</title></head><body></body></html>"

static int run_with(const pb_reply *script, pa_cap *c) {
  g_script = script; g_calls = 0;
  memset(c, 0, sizeof *c);
  intel_sink sink = { c, pa_emit };
  source_ctx ctx = {0};
  ctx.entity = "test@example.com";
  return run(&ctx, &sink);
}

int main(void) {
  printf("test_paste_site_refused\n");
  pa_cap c;

  static const pb_reply refused[] = {
    { "psbdmp.ws", FEED_ST_TRANSPORT, NULL },
    { "grep.app", 403, VERCEL_403 },
    { "web.archive.org", FEED_ST_TRANSPORT, NULL },
    { NULL, 0, NULL } };
  int rc = run_with(refused, &c);
  printf("        all refused: rc=%d records=%d calls=%d\n", rc, c.records, g_calls);
  pa_ok(rc == -1 && c.records == 0, "every upstream refused: -1, no record (was 0)");

  static const pb_reply empty[] = {
    { "psbdmp.ws", 200, "[]" },
    { "grep.app", 200, "{\"time\":3,\"hits\":{\"total\":0,\"hits\":[]}}" },
    { "web.archive.org", 200, "[]" },
    { NULL, 0, NULL } };
  rc = run_with(empty, &c);
  pa_ok(rc == 0 && c.records == 0, "every upstream answered nothing: 0, an honest empty");

  static const pb_reply one_empty[] = {
    { "psbdmp.ws", FEED_ST_TRANSPORT, NULL },
    { "grep.app", 403, VERCEL_403 },
    { "web.archive.org", 200, "[]" },
    { NULL, 0, NULL } };
  rc = run_with(one_empty, &c);
  pa_ok(rc == 0 && c.records == 0, "one upstream answered nothing: 0, empty");

  static const pb_reply one_row[] = {
    { "psbdmp.ws", FEED_ST_TRANSPORT, NULL },
    { "grep.app", 403, VERCEL_403 },
    { "web.archive.org", 200,
      "[[\"urlkey\",\"timestamp\",\"original\"],"
      "[\"com,example)/leak\",\"20240101000000\",\"http://example.com/leak?test@example.com\"]]" },
    { NULL, 0, NULL } };
  rc = run_with(one_row, &c);
  pa_ok(rc == 0 && c.records == 1, "one upstream answered a row: 0, the record kept");

  static const pb_reply declared[] = {
    { "psbdmp.ws", FEED_ST_DECLARED_EMPTY, NULL },
    { "grep.app", 403, VERCEL_403 },
    { "web.archive.org", 429, "Too Many Requests" },
    { NULL, 0, NULL } };
  rc = run_with(declared, &c);
  pa_ok(rc == 0 && c.records == 0, "a declared-empty 404 is an answer: 0");

  static const pb_reply envelope[] = {
    { "psbdmp.ws", 200, "{\"error\":\"rate limited\"}" },
    { "grep.app", 403, VERCEL_403 },
    { "web.archive.org", FEED_ST_TRANSPORT, NULL },
    { NULL, 0, NULL } };
  rc = run_with(envelope, &c);
  pa_ok(rc == -1, "an error object where the array belongs is not an answer: -1");

  printf("test_paste_site_refused: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
