/* tests/unit/test_username_osint.c — an impossible handle is no profile.
 *
 * 2026-12-09. SOCIAL_USERNAME stored profiles for handles that exist nowhere
 * (the port audit counted 3; two runs that day, with qzx7vkw2pmj9tfr4lhyd and
 * xk4w9qpz2rmv8tjb7ncl, stored 2 each — Facebook and Telegram, both from the
 * Sherlock table):
 *   - Facebook: www.facebook.com/<anything> 302s to /login/?next=…; the
 *     redirect is followed and the 200 login page has no "not found" in it,
 *     so the "NOT-FOUND text absent" check called it a profile;
 *   - Telegram: listed as response_text with `tgme_page_title`, which is the
 *     element only a REAL profile page has, so absence (= no such user) was
 *     read as found.
 * Pinned with excerpts of the pages recorded that day (the element each
 * verdict turns on is verbatim; the rest of the page is cut):
 *   1. the Facebook login wall is not a profile, under every check type;
 *   2. Telegram: the no-such-user page is not a profile, a real one is;
 *   3. a Cloudflare challenge is not a profile;
 *   4. the text checks still find a real page (Steam, Hacker News);
 *   5. (audit 2026-12-12) a text-check hit is kept only when the CONTROL
 *      handle's page shows the site's own not-found phrase: a consent page,
 *      an unknown interstitial, a 403/429 or a failed control is inconclusive;
 *   6. the handle is percent-encoded into the URL;
 *   7. no two enabled platform rows probe the same URL (11 exact duplicate
 *      rows and 5 templates under two names collapsed profile rows onto one
 *      uid in the 2026-12-13 measurement). */
#include "../../collectors/sources/username_osint.c"
#include "_port_audit_helpers.h"

static const char FB_LOGIN_WALL[] =
  "<!DOCTYPE html><html lang=\"en\" id=\"facebook\"><head><meta charset=\"utf-8\" />"
  "<title>Log into Facebook</title></head><body>"
  "<form id=\"login_form\" noValidate=\"\" method=\"POST\"></form></body></html>";

static const char TG_ABSENT[] =
  "<title>Telegram: Contact @qzx7vkw2pmj9tfr4lhyd</title>\n"
  "    <div class=\"tgme_page_wrap\">\n"
  "        <div class=\"tgme_page\">\n"
  "          <div class=\"tgme_page_icon\">\n"
  "  <i class=\"tgme_icon_user\"></i>\n"
  "</div>\n"
  "<div class=\"tgme_page_description\">\n"
  "  If you have <strong>Telegram</strong>, you can contact <a class=\"tgme_username_link\" "
  "href=\"tg://resolve?domain=qzx7vkw2pmj9tfr4lhyd\">@qzx7vkw2pmj9tfr4lhyd</a> right away.\n"
  "</div>\n";

static const char TG_PRESENT[] =
  "<title>Telegram: Contact @torvalds</title>\n"
  "    <div class=\"tgme_page_wrap\">\n"
  "        <div class=\"tgme_page\">\n"
  "          <div class=\"tgme_page_photo\">\n"
  "<div class=\"tgme_page_title\"><span dir=\"auto\">ToRvaLDs</span></div>\n"
  "<div class=\"tgme_page_extra\">\n";

static const char CF_CHALLENGE[] =
  "<!DOCTYPE html><html><head><title>Just a moment...</title></head>"
  "<body><script>window._cf_chl_opt={cvId: '3'};</script></body></html>";

static const char HN_ABSENT[] = "No such user.";
static const char HN_PRESENT[] =
  "<html><head><title>Profile: torvalds | Hacker News</title></head><body>"
  "<table><tr><td>user:</td><td>torvalds</td></tr></table></body></html>";

static const platform_t *row(const char *name, const char *check_type) {
  for (size_t i = 0; i < sizeof PLATFORMS / sizeof PLATFORMS[0]; i++)
    if (!strcmp(PLATFORMS[i].name, name) && !strcmp(PLATFORMS[i].check_type, check_type))
      return &PLATFORMS[i];
  return NULL;
}

int main(void) {
  printf("test_username_osint\n");
  const platform_t *fb = row("Facebook", "response_text");
  const platform_t *tg = row("Telegram", "found_text");
  const platform_t *hn = row("HackerNews", "response_text");
  pa_ok(fb && tg && hn, "the table has Facebook, Telegram (found_text) and HackerNews rows");
  if (!fb || !tg || !hn) return 1;

  pa_ok(!judge_page(fb, 200, FB_LOGIN_WALL), "Facebook login wall (200 after the 302): no profile");
  pa_ok(page_is_wall(FB_LOGIN_WALL), "the login wall is a wall");
  pa_ok(!judge_page(tg, 200, TG_ABSENT), "Telegram, no such user: no profile");
  pa_ok(judge_page(tg, 200, TG_PRESENT), "Telegram, torvalds: a profile");
  pa_ok(!judge_page(hn, 200, CF_CHALLENGE), "a Cloudflare challenge: no profile");
  pa_ok(!judge_page(hn, 200, HN_ABSENT), "Hacker News 'No such user.': no profile");
  pa_ok(judge_page(hn, 200, HN_PRESENT), "Hacker News, torvalds: a profile");
  pa_ok(!judge_page(hn, 403, HN_PRESENT), "a 403 is not a profile");
  pa_ok(!judge_page(hn, 429, HN_PRESENT), "a 429 is not a profile");
  pa_ok(!page_is_wall(TG_PRESENT) && !page_is_wall(HN_PRESENT), "a real profile is not a wall");
  pa_ok(!judge_page(hn, 302, HN_PRESENT), "a 3xx body is not judged");

  /* 5: a wall no marker list knows. judge_page alone calls it a profile
   * (the not-found phrase is absent), which is the finding; the control
   * settles it. */
  static const char CONSENT[] =
    "<html><head><title>Before you continue</title></head><body>"
    "<form action=\"/consent\">We use cookies</form></body></html>";
  pa_ok(judge_page(hn, 200, CONSENT), "(an unknown consent page passes the phrase check alone)");
  pa_ok(!control_confirms(hn, 0, 200, CONSENT),
        "control also got the consent page: inconclusive, no profile");
  pa_ok(control_confirms(hn, 0, 200, HN_ABSENT), "control shows 'No such user.': the hit stands");
  pa_ok(control_confirms(hn, 0, 404, HN_ABSENT), "...also when the site says it on a 404");
  pa_ok(!control_confirms(hn, -1, 0, NULL), "control transport failure: inconclusive");
  pa_ok(!control_confirms(hn, 0, 429, HN_ABSENT), "control 429: inconclusive");
  pa_ok(!control_confirms(hn, 0, 403, "Forbidden"), "control 403: inconclusive");
  pa_ok(!control_confirms(hn, 0, 200, CF_CHALLENGE), "control is a challenge: inconclusive");
  pa_ok(control_confirms(tg, 0, 200, TG_ABSENT), "found_text: control lacks the marker, hit stands");
  pa_ok(!control_confirms(tg, 0, 200, TG_PRESENT),
        "found_text: control shows the marker too, the marker proves nothing");

  /* 6 */
  char u[256];
  fill_url(u, sizeof u, "https://example.com/u/{}/about", "a/b?c d#e");
  pa_ok(!strcmp(u, "https://example.com/u/a%2Fb%3Fc%20d%23e/about"), "the handle is percent-encoded");
  fill_url(u, sizeof u, "https://example.com/u/{}", "tor.valds_1-x");
  pa_ok(!strcmp(u, "https://example.com/u/tor.valds_1-x"), "an ordinary handle is unchanged");

  /* 7 */
  int dups = 0, np = (int)(sizeof PLATFORMS / sizeof PLATFORMS[0]);
  for (int i = 0; i < np; i++) if (PLATFORMS[i].enabled) {
    char a[1024]; fill_url(a, sizeof a, PLATFORMS[i].url_template, "dupcheck");
    for (int j = 0; j < i; j++) if (PLATFORMS[j].enabled) {
      char b[1024]; fill_url(b, sizeof b, PLATFORMS[j].url_template, "dupcheck");
      if (!strcmp(a, b)) {
        dups++;
        printf("        duplicate URL: %s and %s\n", PLATFORMS[j].name, PLATFORMS[i].name);
      }
    }
  }
  pa_ok(dups == 0, "no two enabled platform rows probe the same URL");
  printf("test_username_osint: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
