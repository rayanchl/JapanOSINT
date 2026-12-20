/* test_collector_failsets.c — the collectors' shared refusal helpers, offline.
 *
 * Audit round 3 (2026-12-13): several multi-fetch collectors returned 0 with
 * no rows when a fetch was refused, so a refusal read as an honest empty
 * (rule 1). They now record every fetch in a jo_failset
 * (collectors/sources/_partial_failure.inc) and the XML feeds check their root
 * element (trn_xml_root_is, collectors/sources/trn_common.inc). Pinned:
 *   1. a run where something failed and nothing was stored is -1;
 *   2. a run where something failed and something was stored is 0 and files
 *      exactly one collector-fetch-failure notice naming the endpoint, with
 *      no query string (keys live there);
 *   3. a run where nothing failed files nothing;
 *   4. the XML root check accepts the service's root past a prolog and
 *      refuses an HTML page or another root. */
#include "../../lib/jocore.h"   /* every trn_* collector includes it first (jo_sv) */
#include "../../collectors/sources/trn_common.inc"
#include <assert.h>

static int g_fail;
static void ok(int c, const char *what) {
  printf("%s %s\n", c ? "  ok   " : "FAIL   ", what);
  if (!c) g_fail++;
}

typedef struct { int n; char last_type[64]; char last_props[2048]; } cap_t;
static int cap_emit(intel_sink *s, const intel_item *it) {
  cap_t *c = (cap_t *)s->ctx;
  c->n++;
  snprintf(c->last_type, sizeof c->last_type, "%s", it->record_type ? it->record_type : "");
  snprintf(c->last_props, sizeof c->last_props, "%s",
           it->properties_json ? it->properties_json : "");
  return 0;
}

int main(void) {
  printf("test_collector_failsets\n");
  cap_t c = {0};
  intel_sink sink = { .ctx = &c, .emit = cap_emit };

  /* 1. failed + nothing stored */
  jo_failset f;
  jo_failset_init(&f);
  jo_failset_note(&f, "https://a.example/x?key=SECRET", 0, 403, NULL);
  jo_failset_note(&f, "https://b.example/y", 1, 200, NULL);
  ok(jo_failset_rc(&f, 0) == -1, "a refusal with nothing stored is a failure (-1)");
  jo_failset_flush(&f, &sink, "SRC", "q", 0);
  ok(c.n == 0, "nothing stored: no notice (the scheduler discloses the -1)");

  /* 2. failed + something stored */
  jo_failset_init(&f);
  jo_failset_note(&f, "https://user:pw@a.example/x?key=SECRET#frag", 0, 429, NULL);
  jo_failset_note(&f, "https://b.example/y", 1, 200, NULL);
  ok(jo_failset_rc(&f, 3) == 0, "a refusal beside stored records is not a failed run");
  jo_failset_flush(&f, &sink, "SRC", "q", 3);
  ok(c.n == 1 && strcmp(c.last_type, "collector-fetch-failure") == 0,
     "one collector-fetch-failure notice is filed");
  ok(strstr(c.last_props, "https://a.example/x\"") != NULL,
     "the failed endpoint is named as scheme://host/path");
  ok(!strstr(c.last_props, "SECRET") && !strstr(c.last_props, "pw@"),
     "no query string or userinfo in the notice");
  ok(strstr(c.last_props, "\"http_status\":429") != NULL, "the refusal's status is stated");

  /* 3. nothing failed */
  c.n = 0;
  jo_failset_init(&f);
  jo_failset_note(&f, "https://b.example/y", 1, 200, NULL);
  ok(jo_failset_rc(&f, 0) == 0, "every fetch answered, nothing found: honest empty (0)");
  jo_failset_flush(&f, &sink, "SRC", "q", 0);
  ok(c.n == 0, "nothing failed: no notice");

  /* stored unknown (-1): the notice is still filed, records_stored null */
  jo_failset_init(&f);
  jo_failset_note(&f, "https://c.example/z", 0, 0, NULL);
  jo_failset_flush(&f, &sink, "SRC", "leg", -1);
  ok(c.n == 1 && strstr(c.last_props, "\"records_stored\":null") != NULL,
     "a leg that cannot see the run's count files the notice with records_stored null");

  /* 4. XML roots */
  ok(trn_xml_root_is("<?xml version=\"1.0\"?><response><camera/></response>", "response"),
     "root after an XML declaration");
  ok(trn_xml_root_is("\xEF\xBB\xBF<?xml version=\"1.0\"?>\n<!-- c -->\n"
                     "<ArrayOfObjStation xmlns=\"x\">", "ArrayOfObjStation"),
     "root after a BOM, a declaration and a comment");
  ok(trn_xml_root_is("<ArrayOfObjTrainPositions xmlns=\"x\" />", "ArrayOfObjTrainPositions"),
     "an empty root element (the honest overnight empty)");
  ok(trn_xml_root_is("<ns:response>", "response"), "a namespace prefix is ignored");
  ok(!trn_xml_root_is("<!DOCTYPE html><html><body>busy</body></html>", "response"),
     "an HTML page is not the feed");
  ok(!trn_xml_root_is("<error>quota</error>", "response"), "another root is not the feed");
  ok(!trn_xml_root_is("{\"error\":1}", "response"), "a JSON body is not the feed");
  ok(!trn_xml_root_is("<responses>", "response"), "a longer name does not match");

  printf("test_collector_failsets: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
