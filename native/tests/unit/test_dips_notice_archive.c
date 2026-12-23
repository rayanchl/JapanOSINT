/* tests/unit/test_dips_notice_archive.c — DRONE_REGISTRY reads the DIPS notice
 * ARCHIVE, every notice with its text, and never the portal's chrome.
 *
 * Measured 2026-12-13 (docs/handwritten-pivot-probe-2026-12-13.md): the row
 * stored the portal's own links (English, ログイン, よくある質問) as records.
 * PR #145 made it a feed of the front page's newsLists box, which shows only
 * the 10 newest titles; the archive (/portal/noticeList/, ossportal host)
 * held 30 notices with their full text on 2026-12-23 (rule 2). The body below
 * is trimmed from that page: header menu and footer outside <main>, notices
 * as h2.heading05 + div.accordionContent. Pinned:
 *   1. every notice in <main> is emitted with title, date and body text;
 *   2. identity stays dips-notice:<date>:<title> (the front-page feed's key);
 *   3. nothing from the header menu or the footer becomes a record;
 *   4. a body that is not the notice list (a maintenance Sorry page, or the
 *      front page) is -1, a failed fetch (rule 1), not an empty feed. */
#include "../../collectors/sources/infra_sensing.c"
#include "core/intel.h"

static int g_fail;
static void ok(int c, const char *what) {
  printf("%s %s\n", c ? "  ok   " : "FAIL   ", what);
  if (!c) g_fail++;
}

static int g_records;
static char g_titles[4096], g_keys[2048], g_summaries[4096];
static int cap_emit(intel_sink *s, const intel_item *it) {
  (void)s;
  if (intel_item_is_notice(it)) return 1;
  g_records++;
  size_t n;
  n = strlen(g_titles);
  snprintf(g_titles + n, sizeof g_titles - n, "%s|", it->title ? it->title : "");
  n = strlen(g_keys);
  snprintf(g_keys + n, sizeof g_keys - n, "%s|", it->remote_key ? it->remote_key : "");
  n = strlen(g_summaries);
  snprintf(g_summaries + n, sizeof g_summaries - n, "%s|", it->summary ? it->summary : "");
  return 1;
}
static void reset(void) { g_records = 0; g_titles[0] = g_keys[0] = g_summaries[0] = 0; }

static const char ARCHIVE[] =
  "<html><head><title>お知らせ</title></head><body>"
  "<form action=\"/portal/noticeList/\" method=\"POST\"><header class=\"header\"><nav><ul>"
  "<li class=\"item pc\"><a href=\"/portal/manual/\"><span class=\"sideTxt\">利用ガイド/マニュアル</span></a></li>"
  "<li><a href=\"/portal/top/?lang=en\">English</a></li>"
  "<li class=\"btn\"><a href=\"/portal/login/exec?lang=ja\"><span>ログイン</span></a></li>"
  "</ul></nav></header>\n"
  "<main><section><h1 class=\"heading01\"><span>お知らせ</span></h1><div class=\"inner\">"
  "<p>ドローン情報基盤システムのお知らせを掲載します。</p>"
  "<div class=\"errorMsg\"><p class=\"errorTxt\"></p></div>\n"
  "<h2 class=\" heading05 accordion active \">\n"
  "  <div >【重要】マイナポータルサイトを利用した本人確認方法の一時停止について</div>\n"
  "  <span><div >2026/12/22</div></span>\n"
  "</h2>\n"
  "<div class=\"accordionContent\" style=\"display: block;\"><p>\n"
  "  現在、マイナポータルサイトの一時停止に伴い、DIPS2.0で同サイトを利用した本人確認のお手続きができない状況となっております。\n"
  "  <br />なお、再開が決まり次第、本欄にてお知らせいたします。<br />\n"
  "</p></div>\n"
  "<h2 class=\" heading05 accordion  \">\n"
  "  <div >【計画停止】【全般】9月28日(月)15時頃から23時頃までご利用できません。</div>\n"
  "  <span><div >2026/09/16</div></span>\n"
  "</h2>\n"
  "<div class=\"accordionContent\"><p>\n"
  "  ドローン情報基盤システム2.0は、システムメンテナンスのため、以下の時間帯はご利用いただけません。<br />\n"
  "</p></div>\n"
  "<div class=\"btn back\"><a id=\"btn_back\" href=\"/portal/top/\"> <span>戻る</span></a></div>"
  "</div></section></main>\n"
  "<div><footer class=\"footer\"><ul>"
  "<li><a href=\"/contents/portal/privacyPolicy.html\" target=\"_blank\">個人情報保護</a></li>"
  "<li><a href=\"/contents/portal/termsDetails.html\" target=\"_blank\">利用規約</a></li>"
  "</ul></footer></div></form></body></html>";

/* The front page: a newsLists box, no <main> notice archive. */
static const char FRONT[] =
  "<html><body><div class=\"newsLists\"><ul><li><div class=\"date\">2026/12/22</div>"
  "<p class=\"title\">【重要】マイナポータルサイトを利用した本人確認方法の一時停止について</p>"
  "</li></ul></div></body></html>";

static const char SORRY[] =
  "<html><head><title>ただいまメンテナンス中です</title></head><body>"
  "<main><p>ドローン情報基盤システム2.0はシステムメンテナンス中です。</p></main></body></html>";

int main(void) {
  printf("test_dips_notice_archive\n");
  intel_sink sink = { .ctx = NULL, .emit = cap_emit };
  int found = -1;

  reset();
  int r = dips_emit_notices(ARCHIVE, DIPS_NOTICE_URL, &sink, &found);
  ok(r == 2 && found == 2 && g_records == 2, "archive: both notices emitted");
  ok(strstr(g_titles, "【重要】マイナポータルサイトを利用した本人確認方法の一時停止について|") &&
     strstr(g_titles, "【計画停止】【全般】9月28日(月)15時頃から23時頃までご利用できません。|"),
     "archive: titles are the notice headings");
  ok(strstr(g_keys, "dips-notice:2026/12/22:【重要】マイナポータルサイト") &&
     strstr(g_keys, "dips-notice:2026/09/16:【計画停止】"),
     "identity unchanged: dips-notice:<date>:<title>");
  ok(strstr(g_summaries, "再開が決まり次第") &&
     strstr(g_summaries, "システムメンテナンスのため") &&
     !strstr(g_summaries, "再開が決まり次第、本欄にてお知らせいたします。 ドローン情報基盤システム2.0は"),
     "each notice carries its own body, not the next one's");
  ok(!strstr(g_titles, "English") && !strstr(g_titles, "ログイン") &&
     !strstr(g_titles, "利用ガイド") && !strstr(g_titles, "個人情報保護") &&
     !strstr(g_titles, "戻る"),
     "no header menu, back button or footer link stored");

  reset();
  r = dips_emit_notices(FRONT, DIPS_NOTICE_URL, &sink, &found);
  ok(r == -1 && g_records == 0, "front page (no archive in <main>): -1");
  reset();
  r = dips_emit_notices(SORRY, DIPS_NOTICE_URL, &sink, &found);
  ok(r == -1 && g_records == 0, "maintenance Sorry page: -1, a failed fetch");
  reset();
  r = dips_emit_notices(NULL, DIPS_NOTICE_URL, &sink, &found);
  ok(r == -1 && g_records == 0, "no body: -1");

  printf("test_dips_notice_archive: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
