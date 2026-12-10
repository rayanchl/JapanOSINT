/* tests/unit/test_dark_web_monitor.c — the search engine's own address is not
 * a dark-web mention of the query.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). Ahmia now
 * redirects /search/?q= to its homepage without a session token, and the port
 * took every ".onion" on whatever page came back — the homepage carries one,
 * Ahmia's own — so every query stored one "mention" (OSINTsaas AUDIT.md
 * §0g.3 found the same in the original). Pinned:
 *   1. the homepage (no result list) is NOT an answer, and yields no onion;
 *   2. a result page yields the result onions and never Ahmia's own;
 *   3. Ahmia's "no results" page is an answer with nothing in it. */
#include "../../collectors/sources/dark_web_monitor.c"
#include <assert.h>

static int g_fail;
static void ok(int c, const char *what) {
  printf("%s %s\n", c ? "  ok   " : "FAIL   ", what);
  if (!c) g_fail++;
}

int main(void) {
  printf("test_dark_web_monitor\n");
  const char *home =
    "<html><head><title>Ahmia</title></head><body><form id=\"searchForm\" "
    "action=\"/search/\"><input name=\"q\"><input type=\"hidden\" name=\"ac2e1d\" "
    "value=\"x\"></form><footer>Tor: juhanurmihxlp77nkq76byazcldy2hlmovfu2epvl5ankdibsot4csyd.onion"
    "</footer></body></html>";
  int reached = 7;
  cJSON *o = ahmia_onions_from_page(home, &reached);
  ok(o == NULL && reached == 0, "the homepage is not a result page: not searched, no onion");
  cJSON_Delete(o);

  const char *results =
    "<header>juhanurmihxlp77nkq76byazcldy2hlmovfu2epvl5ankdibsot4csyd.onion</header>"
    "<ol><li class=\"result\"><h4><a href=\"/search/redirect?redirect_url="
    "http://abcdefghijklmnopabcdefghijklmnopabcdefghijklmnopabcd.onion/\">x</a></h4>"
    "<cite>abcdefghijklmnopabcdefghijklmnopabcdefghijklmnopabcd.onion</cite></li>"
    "<li class=\"result\"><cite>zyxwvutsrqponmlkzyxwvutsrqponmlkzyxwvutsrqponmlkzyxw.onion</cite></li>"
    "</ol><footer>juhanurmihxlp77nkq76byazcldy2hlmovfu2epvl5ankdibsot4csyd.onion</footer>";
  o = ahmia_onions_from_page(results, &reached);
  int self = 0;
  const cJSON *x;
  cJSON_ArrayForEach(x, o) if (strstr(x->valuestring, "juhanurmihx")) self = 1;
  ok(reached == 1 && cJSON_GetArraySize(o) == 2 && !self,
     "a result page: the two result onions, never Ahmia's own");
  cJSON_Delete(o);

  o = ahmia_onions_from_page("<p>No results found for \"zzqq\"</p>", &reached);
  ok(o && reached == 1 && cJSON_GetArraySize(o) == 0, "no-results page: answered, empty");
  cJSON_Delete(o);

  printf("test_dark_web_monitor: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
