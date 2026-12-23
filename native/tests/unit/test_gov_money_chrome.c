/* tests/unit/test_gov_money_chrome.c — gov_money.c stores a page's records,
 * never its chrome, and a refused page is a failure, never an empty source.
 *
 * Measured 2026-12-13 (docs/handwritten-pivot-probe-2026-12-13.md) and
 * re-measured 2026-12-23:
 *   - ASSET_DISCLOSURE answered HTTP 404 with rc=0 records=0 and no
 *     fetch-failure notice (rule 1). The page moved; a refused page now
 *     returns -1 so the scheduler files collector-fetch-failure (pinned
 *     here against a local stub that answers 404).
 *   - On the moved page the only anchor admitted was the breadcrumb
 *     "各種手続", stored as an asset-disclosure record. The scan is now scoped
 *     to the content container (div#MainContentsArea2 .. FooterBlock), which
 *     holds no link: 0 records, rc 0. A page without the container is not the
 *     page the source reads: -1.
 *   - POLITICAL_FUNDS kept the language selector (English, 中文 ...) until
 *     href_must limited it to /senkyo/seiji_s/seijishikin/reports/.
 * The bodies below are trimmed from the live pages (UTF-8; the live pages are
 * Shift_JIS and gm_fetch_utf8() transcodes them before the scan). */
#include "../../collectors/sources/gov_money.c"
#include "core/intel.h"

#include "free_port.h"
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

static int g_fail;
static void ok(int c, const char *what) {
  printf("%s %s\n", c ? "  ok   " : "FAIL   ", what);
  if (!c) g_fail++;
}

static int g_records;
static char g_titles[2048];
static int cap_emit(intel_sink *s, const intel_item *it) {
  (void)s;
  if (intel_item_is_notice(it)) return 1;
  g_records++;
  size_t have = strlen(g_titles);
  snprintf(g_titles + have, sizeof g_titles - have, "%s|", it->title ? it->title : "");
  return 1;
}
static void reset(void) { g_records = 0; g_titles[0] = 0; }

static const char SISAN[] =
  "<HTML><BODY><DIV id=HeaderBlock><UL id=MapandHelp>"
  "<LI><A tabIndex=2 href=\"/internet/itdb_annai.nsf/html/statics/sitemap.htm\">サイトマップ</A></LI>"
  "</UL></DIV><DIV id=\"BodyBlock\"><div id=\"read\"><div id=\"breadcrumb\">"
  "<A href=\"/\">衆議院トップページ</a>\n"
  "＞<a href=\"/internet/index.nsf/html/tetsuzuki_top.htm\">各種手続</a>\n"
  "＞衆議院議員の資産等報告書等の閲覧(資産公開)案内</div>"
  "<div id=\"MainContentsArea2\"><div class=\"shisan\">"
  "<h1 id=\"TopContents\">衆議院議員の資産等報告書等の閲覧(資産公開)案内</h1>"
  "<p>次の要領で閲覧できます。</p><ol><li><h2>閲覧場所</h2></li>"
  "<p>東京都千代田区永田町２−２−１　衆議院第一議員会館地下１階</p></ol>"
  "</div></div></div></div>"
  "<DIV id=FooterBlock><UL id=FooterLine1>"
  "<LI><a title=お問い合わせ href=\"/internet/itdb_annai.nsf/html/statics/mail.htm\">お問い合わせ</a></LI>"
  "</UL></DIV></BODY></HTML>";

static const char POLIFUNDS[] =
  "<html><body><header><ul class=\"lang\">"
  "<li><a href=\"/english/index.html\">English</a></li>"
  "<li><a href=\"/chinese/index.html\">中文简体</a></li></ul>"
  "<a href=\"/menu_seisaku/index.html\">政策</a></header><main>"
  "<a href=\"/senkyo/seiji_s/seijishikin/reports/SD20261127.html\">令和8年11月27日公表（令和8年分　解散分）</a>"
  "<a href=\"/senkyo/seiji_s/seijishikin/reports/SS20261127/\">令和8年11月27日公表（令和7年分　定期公表）</a>"
  "</main><footer><a href=\"/menu_kyotsuu/sitemap.html\">サイトマップ</a></footer></body></html>";

/* python3 stub: every path answers 404 with an HTML error page. */
static const char *STUB_PY =
  "import os\n"
  "from http.server import BaseHTTPRequestHandler,HTTPServer\n"
  "class H(BaseHTTPRequestHandler):\n"
  " def do_GET(self):\n"
  "  if self.path=='/ready': self.send_response(200);self.end_headers();self.wfile.write(b'ok');return\n"
  "  b=b'<html><body><h1>404 Not Found</h1></body></html>'\n"
  "  self.send_response(404);self.send_header('Content-Type','text/html')\n"
  "  self.send_header('Content-Length',str(len(b)));self.end_headers();self.wfile.write(b)\n"
  " def log_message(self,*a):pass\n"
  "HTTPServer(('127.0.0.1',int(os.environ['P'])),H).serve_forever()\n";

static pid_t g_stub;
static char g_stub_path[96];

static int stub_start(int port) {
  snprintf(g_stub_path, sizeof g_stub_path, "%s/jo_gm404_%d.py",
           getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
  FILE *f = fopen(g_stub_path, "w");
  if (!f) return -1;
  fputs(STUB_PY, f);
  fclose(f);
  fflush(stdout);
  g_stub = fork();
  if (g_stub < 0) return -1;
  if (g_stub == 0) {
    char ps[16];
    snprintf(ps, sizeof ps, "%d", port);
    setenv("P", ps, 1);
    if (!freopen("/dev/null", "w", stderr)) { /* harmless */ }
    execlp("python3", "python3", g_stub_path, (char *)NULL);
    _exit(127);
  }
  char url[96];
  snprintf(url, sizeof url, "http://127.0.0.1:%d/ready", port);
  http_client *hc = http_client_new();
  for (int i = 0; i < 100; i++) {
    http_response hr = {0};
    int rc = http_request(hc, "GET", url, NULL, NULL, 0, 1000, 0, &hr);
    long st = hr.status;
    http_response_free(&hr);
    if (rc == 0 && st == 200) { http_client_free(hc); return 0; }
    usleep(100 * 1000);
  }
  http_client_free(hc);
  return -1;
}

static void stub_stop(void) {
  if (g_stub > 0) { kill(g_stub, SIGKILL); waitpid(g_stub, NULL, 0); g_stub = 0; }
  if (g_stub_path[0]) unlink(g_stub_path);
}

int main(void) {
  printf("test_gov_money_chrome\n");
  intel_sink sink = { .ctx = NULL, .emit = cap_emit };
  char *h;

  /* 1. ASSET_DISCLOSURE: the breadcrumb is what an unscoped scan admits... */
  reset();
  h = strdup(SISAN);
  int r = gm_scan_anchors(&sink, h, "https://x/sisan.htm", NULL, "Diet Asset Disclosure",
                          "asset-disclosure", "https://www.shugiin.go.jp", NULL, 30,
                          "assets", NULL, NULL);
  free(h);
  /* The live footer anchors are upper-case <A>, which the scan never reads;
   * the fixture spells one in lower case so the scope END is exercised too. */
  ok(r == 2 && strstr(g_titles, "各種手続") && strstr(g_titles, "お問い合わせ"),
     "unscoped scan admits the breadcrumb (the 2026-12-23 defect) and a footer link");

  /* ...and the scoped scan, as run_assets runs it, admits nothing. */
  reset();
  h = strdup(SISAN);
  r = gm_scan_anchors(&sink, h, "https://x/sisan.htm", NULL, "Diet Asset Disclosure",
                      "asset-disclosure", "https://www.shugiin.go.jp", NULL, 30,
                      "assets", "id=\"MainContentsArea2\"", "id=FooterBlock");
  free(h);
  ok(r == 0 && g_records == 0, "scoped asset scan: no breadcrumb, no footer, rc 0");

  /* A page without the content container is not the page: -1. */
  reset();
  h = strdup("<html><body><a href=\"/x\">各種手続</a></body></html>");
  r = gm_scan_anchors(&sink, h, "https://x/sisan.htm", NULL, "Diet Asset Disclosure",
                      "asset-disclosure", "https://www.shugiin.go.jp", NULL, 30,
                      "assets", "id=\"MainContentsArea2\"", "id=FooterBlock");
  free(h);
  ok(r == -1 && g_records == 0, "page without the content container: -1, no record");

  /* 2. POLITICAL_FUNDS: href_must keeps only the report pages. */
  reset();
  h = strdup(POLIFUNDS);
  r = gm_scan_anchors(&sink, h, "https://www.soumu.go.jp/senkyo/seiji_s/seijishikin/",
                      "/senkyo/seiji_s/seijishikin/reports/", "Political Funds",
                      "political-funds-report", "https://www.soumu.go.jp", NULL, 0,
                      "polifunds", NULL, NULL);
  free(h);
  ok(r == 2 && g_records == 2 && !strstr(g_titles, "English") &&
     !strstr(g_titles, "中文") && !strstr(g_titles, "サイトマップ"),
     "political funds: 2 report links, no language selector, menu or footer");

  /* 3. A 404 is a failure (-1), never an empty source. */
  setenv("JO_HTTP_BLOCK_PRIVATE", "0", 1);
  http_client_global_init();
  int port = jo_free_port();
  if (port <= 0 || stub_start(port) != 0) {
    printf("FAIL   python3 stub did not start on port %d\n", port);
    stub_stop();
    return 1;
  }
  source_ctx ctx;
  memset(&ctx, 0, sizeof ctx);
  ctx.http = http_client_new();
  ctx.source_id = "ASSET_DISCLOSURE";
  char url[128];
  snprintf(url, sizeof url, "http://127.0.0.1:%d/internet/statics/shiryo/sisan.htm", port);
  reset();
  r = gm_emit_anchors_scoped(&ctx, &sink, url, NULL, "Diet Asset Disclosure",
                             "asset-disclosure", "https://www.shugiin.go.jp", NULL, 30,
                             "assets", "id=\"MainContentsArea2\"", "id=FooterBlock");
  ok(r == -1 && g_records == 0, "HTTP 404 on the asset page: -1, no record");
  reset();
  r = gm_emit_anchors(&ctx, &sink, url, "/senkyo/seiji_s/seijishikin/reports/",
                      "Political Funds", "political-funds-report",
                      "https://www.soumu.go.jp", NULL, 0, "polifunds");
  ok(r == -1 && g_records == 0, "HTTP 404 on the funds index: -1, no record");
  http_client_free(ctx.http);
  stub_stop();

  printf("test_gov_money_chrome: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
