/* tests/unit/test_gov_money_chrome.c — gov_money.c stores a page's records,
 * never its chrome; reads every anchor the page has, in either case; and a
 * refused page is a failure, never an empty source.
 *
 * Measured 2026-12-13 (docs/handwritten-pivot-probe-2026-12-13.md) and
 * 2026-12-23:
 *   - ASSET_DISCLOSURE answered HTTP 404 with rc=0 records=0 and no
 *     fetch-failure notice (rule 1). A refused page now returns -1 so the
 *     scheduler files collector-fetch-failure (pinned against a local stub
 *     that answers 404).
 *   - On the moved page the only anchor admitted was the breadcrumb
 *     "各種手続", and every member's name answered empty although the reports
 *     exist (on paper). The row is now a feed of ONE record: the page's own
 *     heading and content text, no breadcrumb, menu or footer. A page without
 *     the content container is -1.
 *   - gm_scan_anchors() had its own scanner that matched only `<a ` and
 *     `href="`, so upper-case `<A HREF=…>`, single-quoted and unquoted hrefs
 *     were never read. It now uses html_anchor_next(), and a relative href
 *     resolves against the page URL.
 *   - GEPS_PROCUREMENT and LOCAL_TENDERS serve no listing (an empty search
 *     form; a portal-merged notice): a 200 that is not a listing is -1.
 *   - CUSTOMS_TRADE stored its global and side menus: now div#contentsArea
 *     up to div#sideNavi only, and href_must reads the resolved link.
 *   - POLITICAL_FUNDS kept the language selector until href_must limited it
 *     to /senkyo/seiji_s/seijishikin/reports/.
 * The bodies below are trimmed from the live pages (UTF-8; the live pages are
 * Shift_JIS and gm_fetch_utf8() transcodes them first). */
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
static char g_titles[4096], g_links[4096], g_summary[4096], g_rtype[64];
static int cap_emit(intel_sink *s, const intel_item *it) {
  (void)s;
  if (intel_item_is_notice(it)) return 1;
  g_records++;
  size_t have = strlen(g_titles);
  snprintf(g_titles + have, sizeof g_titles - have, "%s|", it->title ? it->title : "");
  have = strlen(g_links);
  snprintf(g_links + have, sizeof g_links - have, "%s|", it->link ? it->link : "");
  snprintf(g_summary, sizeof g_summary, "%s", it->summary ? it->summary : "");
  snprintf(g_rtype, sizeof g_rtype, "%s", it->record_type ? it->record_type : "");
  return 1;
}
static void reset(void) {
  g_records = 0; g_titles[0] = g_links[0] = g_summary[0] = g_rtype[0] = 0;
}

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
  "</div></div></div></div>\n<!-- フッターここから -->\n"
  "<DIV id=FooterBlock><UL id=FooterLine1>"
  "<LI><A title=お問い合わせ href=\"/internet/itdb_annai.nsf/html/statics/mail.htm\">お問い合わせ</A></LI>"
  "</UL></DIV></BODY></HTML>";

static const char POLIFUNDS[] =
  "<html><body><header><ul class=\"lang\">"
  "<li><a href=\"/english/index.html\">English</a></li>"
  "<li><a href=\"/chinese/index.html\">中文简体</a></li></ul>"
  "<a href=\"/menu_seisaku/index.html\">政策</a></header><main>"
  "<a href=\"/senkyo/seiji_s/seijishikin/reports/SD20261127.html\">令和8年11月27日公表（令和8年分　解散分）</a>"
  "<a href=\"/senkyo/seiji_s/seijishikin/reports/SS20261127/\">令和8年11月27日公表（令和7年分　定期公表）</a>"
  "</main><footer><a href=\"/menu_kyotsuu/sitemap.html\">サイトマップ</a></footer></body></html>";

/* customs.go.jp-style legacy markup: upper-case tags, unquoted and
 * single-quoted hrefs, a page-relative href, an anchor split over lines. */
static const char LEGACY[] =
  "<HTML><BODY>"
  "<A HREF=\"/toukei/srch/index.htm\">普通貿易統計検索</A>"
  "<A HREF=/toukei/suii/html/time.htm>統計品目表</A>"
  "<a href='/toukei/shinbun/happyou.htm'>報道発表</a>"
  "<a\nhref=\"latest/index.htm\">最近の輸出入動向</a>"
  "<a href=\"#top\">ページトップへ</a>"
  "</BODY></HTML>";

/* customs.go.jp/toukei/info/index.htm, trimmed: global navigation, the
 * content area (新着情報 with a page-relative link, 報道発表, a statistics
 * link, an external related site), the side menu and the footer. */
static const char CUSTOMS[] =
  "<div id=\"container\"><div id=\"head\" class=\"headTop\">"
  "<a href=\"/toukei/info/index_e.htm\">English</a></div>"
  "<div id=\"gNavi\"><ul><li><a href=\"/toukei/sankou/howto/faq.htm\">よくある質問</a></li></ul></div>"
  "<div id=\"contentsArea\" class=\"clearfix\"><div id=\"topMain\">"
  "<h2><span class=\"cmnRss\">新着情報</span></h2>"
  "<dl><dd><a href=\"../latest/index.htm\">令和8年11月分速報発表</a></dd></dl>"
  "<a href=\"/toukei/info/news.htm\">過去の新着情報一覧へ</a>"
  "<a href=\"/toukei/search/futsu1.htm\">普通貿易統計</a>"
  "<a href=\"http://www.stat.go.jp/\" target=\"_blank\">統計局〔各種統計〕</a>"
  "</div><div id=\"sideNavi\">"
  "<a href=\"/toukei/info/contac.htm\">お問合せについて</a></div></div>"
  "<div id=\"footer\"><a href=\"/toukei/sitemap.htm\">サイトマップ</a></div></div>";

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

  /* 1. ASSET_DISCLOSURE: one procedure record, the page's own words. */
  reset();
  int r = gm_emit_asset_procedure(&sink, SISAN, ASSETS_URL);
  ok(r == 1 && g_records == 1, "asset procedure: exactly one record");
  ok(!strcmp(g_titles, "衆議院議員の資産等報告書等の閲覧(資産公開)案内|"),
     "asset procedure: title is the page's h1");
  ok(strstr(g_summary, "衆議院第一議員会館地下１階") && strstr(g_summary, "閲覧場所"),
     "asset procedure: summary is the page's content text");
  ok(!strstr(g_summary, "各種手続") && !strstr(g_summary, "サイトマップ") &&
     !strstr(g_summary, "お問い合わせ") && !strstr(g_summary, "衆議院トップページ"),
     "asset procedure: no breadcrumb, menu or footer in it");
  ok(!strcmp(g_rtype, "asset-disclosure-procedure") && strstr(g_links, ASSETS_URL),
     "asset procedure: record type and the page as link");
  reset();
  r = gm_emit_asset_procedure(&sink, "<html><body><a href=\"/x\">各種手続</a></body></html>",
                              ASSETS_URL);
  ok(r == -1 && g_records == 0, "page without the content container: -1, no record");
  ok(assets_def.kind == SOURCE_KIND_FEED && assets_def.update_interval_sec == 604800,
     "ASSET_DISCLOSURE is a weekly feed, not an entity pivot");

  /* 2. POLITICAL_FUNDS: href_must keeps only the report pages. */
  reset();
  r = gm_scan_anchors(&sink, POLIFUNDS, "https://www.soumu.go.jp/senkyo/seiji_s/seijishikin/",
                      "/senkyo/seiji_s/seijishikin/reports/", "Political Funds",
                      "political-funds-report", "https://www.soumu.go.jp", "polifunds",
                      NULL, NULL);
  ok(r == 2 && g_records == 2 && !strstr(g_titles, "English") &&
     !strstr(g_titles, "中文") && !strstr(g_titles, "サイトマップ"),
     "political funds: 2 report links, no language selector, menu or footer");
  ok(strstr(g_links, "https://www.soumu.go.jp/senkyo/seiji_s/seijishikin/reports/SD20261127.html|") != NULL,
     "a root-relative href resolves to the link it always had (uid unchanged)");

  /* 3. Upper-case and unquoted anchors are read; relative hrefs resolve, and
   *    href_must is tested on the resolved link. */
  reset();
  r = gm_scan_anchors(&sink, LEGACY, "https://www.customs.go.jp/toukei/info/index.htm",
                      "/toukei/", "Customs Trade Statistics", "trade-statistics",
                      "https://www.customs.go.jp", "customs", NULL, NULL);
  ok(r == 4 && g_records == 4, "legacy markup: all 4 /toukei/ anchors read (the old scanner read 0)");
  ok(strstr(g_titles, "普通貿易統計検索") && strstr(g_titles, "統計品目表") &&
     strstr(g_titles, "報道発表") && strstr(g_titles, "最近の輸出入動向") &&
     !strstr(g_titles, "ページトップへ"),
     "legacy markup: <A HREF>, unquoted, single-quoted, <a\\nhref>; no #top");
  ok(strstr(g_links, "https://www.customs.go.jp/toukei/info/latest/index.htm|") != NULL,
     "a page-relative href resolves against the page URL and passes href_must");

  /* 4. CUSTOMS_TRADE: only div#contentsArea .. div#sideNavi is read. */
  reset();
  r = gm_scan_anchors(&sink, CUSTOMS, "https://www.customs.go.jp/toukei/info/index.htm",
                      "/toukei/", "Customs Trade Statistics", "trade-statistics",
                      "https://www.customs.go.jp", "customs", "id=\"contentsArea\"",
                      "id=\"sideNavi\"");
  ok(r == 3 && g_records == 3, "customs: the 3 content links under /toukei/");
  ok(strstr(g_titles, "令和8年11月分速報発表") && strstr(g_titles, "過去の新着情報一覧へ") &&
     strstr(g_titles, "普通貿易統計"),
     "customs: newest release (../latest), news archive, statistics kept");
  ok(!strstr(g_titles, "English") && !strstr(g_titles, "よくある質問") &&
     !strstr(g_titles, "お問合せについて") && !strstr(g_titles, "サイトマップ"),
     "customs: no global menu, side menu or footer");
  reset();
  r = gm_scan_anchors(&sink, LEGACY, "https://www.customs.go.jp/toukei/info/index.htm",
                      "/toukei/", "Customs Trade Statistics", "trade-statistics",
                      "https://www.customs.go.jp", "customs", "id=\"contentsArea\"",
                      "id=\"sideNavi\"");
  ok(r == -1 && g_records == 0, "customs: a page without div#contentsArea is -1");

  /* 5. A 404 is a failure (-1), never an empty source; so is a 200 that is
   *    not a listing (GEPS_PROCUREMENT, LOCAL_TENDERS). */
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
  ctx.source_id = "POLITICAL_FUNDS";
  char url[128];
  snprintf(url, sizeof url, "http://127.0.0.1:%d/senkyo/seiji_s/seijishikin/", port);
  reset();
  r = gm_emit_anchors(&ctx, &sink, url, "/senkyo/seiji_s/seijishikin/reports/",
                      "Political Funds", "political-funds-report",
                      "https://www.soumu.go.jp", "polifunds", NULL, NULL);
  ok(r == -1 && g_records == 0, "HTTP 404 on an index page: -1, no record");
  snprintf(url, sizeof url, "http://127.0.0.1:%d/ready", port);
  reset();
  r = gm_no_listing(&ctx, url, "geps", "tri_WAA0101FM01", "search form");
  ok(r == -1 && g_records == 0, "a 200 that is not a tender listing: -1, no record");
  http_client_free(ctx.http);
  stub_stop();

  printf("test_gov_money_chrome: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
