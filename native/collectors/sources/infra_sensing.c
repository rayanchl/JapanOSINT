/* collectors/osint/sources/infra_sensing.c
 * OSINT services — sensing / recon gaps not already covered by the existing
 * infra collectors (dam levels, lightning, grid demand, airport/port infra all
 * already exist, so they are intentionally NOT duplicated here).
 *   • ZoomEye        — internet-wide scan engine, real API (ZOOMEYE_API_KEY).
 *   • Hunter.io      — corporate email patterns, real API (HUNTER_API_KEY).
 *   • Radio stations — 総務省 無線局等情報検索 (anchor scrape).
 *   • Drone registry — DIPS 無人航空機登録 (scheduled notices feed).
 *   • Hazmat sites   — 危険物・高圧ガス施設 (anchor scrape).
 * Real fetch or honest empty; key-gated APIs return empty without their key. */
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "_jp_osint.inc"
#include "_credential_notice.inc"  /* key gates file a needs-credential notice */

/* ---- ZoomEye host search (NEEDS_KEY) ------------------------------------- */
static int run_zoomeye(const source_ctx *ctx, intel_sink *sink) {
  if (!ctx->entity || !*ctx->entity) return -1;
  const char *key = jo_env("ZOOMEYE_API_KEY");
  if (!key) return jo_needs_credential(sink, ctx->source_id ? ctx->source_id : "zoomeye", "zoomeye", (const char *const[]){"ZOOMEYE_API_KEY", NULL}, NULL, NULL);
  char *q = jo_urlencode(ctx->entity); if (!q) return 0;
  char url[640];
  snprintf(url, sizeof url, "https://api.zoomeye.org/host/search?query=%s+country:JP", q);
  free(q);
  char hdr[160]; snprintf(hdr, sizeof hdr, "API-KEY: %s", key);
  const char *hdrs[] = { hdr, "Accept: application/json", NULL };
  char *body = jo_get(ctx, url, hdrs, "zoomeye");
  if (!body) return jo_fail_rc(jo_last_status(), 0);
  cJSON *root = cJSON_Parse(body); free(body);
  if (!root) return -1;
  int emitted = 0;
  cJSON *matches = cJSON_GetObjectItem(root, "matches");
  cJSON *m = NULL;
  cJSON_ArrayForEach(m, matches) {
    cJSON *ipo = cJSON_GetObjectItem(m, "ip");
    const char *ip = (ipo && cJSON_IsString(ipo)) ? ipo->valuestring : NULL;
    if (!ip) continue;
    char *pj = cJSON_PrintUnformatted(m);
    intel_item it = {0};
    it.remote_key = ip; it.title = ip; it.lang = "en";
    it.record_type = "zoomeye-host"; it.body = pj;
    it.properties_json = "{\"service\":\"ZoomEye\",\"success\":true}";
    it.tags_json = "[\"osint-search\",\"cyber\"]";
    if (sink->emit(sink, &it) >= 0) emitted++;
    free(pj);
  }
  cJSON_Delete(root);
  fprintf(stderr, "[zoomeye] emitted %d\n", emitted);
  return 0;
}

/* ---- Hunter.io domain search (NEEDS_KEY) --------------------------------- */
static int run_hunter(const source_ctx *ctx, intel_sink *sink) {
  if (!ctx->entity || !*ctx->entity) return -1;
  const char *key = jo_env("HUNTER_API_KEY");
  if (!key) return jo_needs_credential(sink, ctx->source_id ? ctx->source_id : "hunter", "hunter", (const char *const[]){"HUNTER_API_KEY", NULL}, NULL, NULL);
  char *q = jo_urlencode(ctx->entity); if (!q) return 0;
  char url[640];
  snprintf(url, sizeof url, "https://api.hunter.io/v2/domain-search?domain=%s&api_key=%s", q, key);
  free(q);
  const char *hdrs[] = { "Accept: application/json", NULL };
  char *body = jo_get(ctx, url, hdrs, "hunter");
  if (!body) return jo_fail_rc(jo_last_status(), 0);
  cJSON *root = cJSON_Parse(body); free(body);
  if (!root) return -1;
  int emitted = 0;
  cJSON *data = cJSON_GetObjectItem(root, "data");
  cJSON *emails = cJSON_GetObjectItem(data, "emails");
  cJSON *e = NULL;
  cJSON_ArrayForEach(e, emails) {
    const char *addr = jo_sv(e, "value");
    if (!addr) continue;
    const char *first = jo_sv(e, "first_name");
    const char *last = jo_sv(e, "last_name");
    const char *pos = jo_sv(e, "position");
    char *pj = cJSON_PrintUnformatted(e);
    char title[256];
    snprintf(title, sizeof title, "%s%s%s", first ? first : "",
             (first && last) ? " " : "", last ? last : "");
    intel_item it = {0};
    it.remote_key = addr; it.title = title[0] ? title : addr;
    it.summary = pos; it.body = pj; it.lang = "en";
    it.record_type = "corporate-email";
    it.properties_json = "{\"service\":\"Hunter.io\",\"success\":true}";
    it.tags_json = "[\"osint-search\",\"email\"]";
    if (sink->emit(sink, &it) >= 0) emitted++;
    free(pj);
  }
  cJSON_Delete(root);
  fprintf(stderr, "[hunter] emitted %d\n", emitted);
  return 0;
}

/* ---- scrape-backed registries (radio / hazmat) --------------------------- */
typedef struct { const char *id, *url, *base, *service, *rectype; } scrape_row;
static const scrape_row ROWS[] = {
  { "RADIO_STATIONS", "https://www.tele.soumu.go.jp/musen/SearchServlet?pageID=2",
    "https://www.tele.soumu.go.jp", "Radio Station Licenses", "radio-station" },
  { "HAZMAT_FACILITIES", "https://www.fdma.go.jp/relocation/neuter/topics/houkokusho/",
    "https://www.fdma.go.jp", "Hazardous-material Facilities", "hazmat-facility" },
};
static int run_scrape(const source_ctx *ctx, intel_sink *sink) {
  for (size_t i = 0; i < sizeof ROWS / sizeof ROWS[0]; i++) {
    if (strcmp(ctx->source_id, ROWS[i].id) != 0) continue;
    const char *q = (ctx->entity && *ctx->entity) ? ctx->entity : NULL;
    jo_emit_anchors(ctx, sink, ROWS[i].url, NULL, ROWS[i].service,
                    ROWS[i].rectype, ROWS[i].base, q, 30, ROWS[i].id);
    return 0;
  }
  return -1;
}

/* ---- DRONE_REGISTRY: DIPS notices (scheduled feed) ----------------------- *
 * The DIPS portal has no public drone or owner records (the register is behind
 * login), so as an entity pivot it only ever listed the portal's own links —
 * English, ログイン, よくある質問 — as "drone-registration" records. What it
 * does publish is its notice list; the feed emits those notices and nothing
 * else.
 *
 * 2026-12-23: the feed read the portal FRONT page (www.dips-reg.mlit.go.jp/drs/,
 * which redirects to ossportal .../portal/top/), whose newsLists box shows only
 * the 10 newest titles and links to the archive "お知らせ一覧・詳細へ"
 * (/portal/noticeList/). The archive is a superset (every front-page title is
 * in it, measured) and carries each notice's full text, so the feed reads the
 * archive: 30 notices with their bodies on the day measured, against 10 bare
 * titles. The archive is one server-rendered page with no pager: ?page=2,
 * ?pageNo=2 and ?p=2 serve the same 30 notices and the page declares no
 * total, so there is nothing further to walk and no known bound to disclose.
 * (www.dips-reg.mlit.go.jp/portal/noticeList/ is a CloudFront 403; the
 * archive lives on the ossportal host the front page redirects to.)
 *
 * Each notice is <h2 class="heading05 accordion"><div>TITLE</div>
 * <span><div>YYYY/MM/DD</div></span></h2> followed by
 * <div class="accordionContent"><p>BODY</p></div>. Identity is
 * dips-notice:<date>:<title>, as the front-page feed keyed it, so a stored
 * row keeps its uid; but the key used to be cut at 140 BYTES, which split a
 * Japanese title mid-character: 7 of the 30 measured keys were invalid UTF-8
 * ("Could not decode to UTF-8" reading the uid column) and two titles of one
 * date sharing their first 140 bytes would have collided. The key now holds
 * the whole title; keys of titles under 140 bytes are byte-identical to the
 * old ones. Only <main> is read: the header menu and the footer are chrome. */
static const char DIPS_NOTICE_URL[] =
  "https://www.ossportal.dips.mlit.go.jp/portal/noticeList/";

/* Parse the archive page. Returns the number of notices emitted, or -1 when
 * the body is not the notice list (a maintenance "Sorry" page or a moved
 * page is a failed fetch, rule 1). *found counts the notices parsed. */
static int dips_emit_notices(const char *html, const char *link,
                             intel_sink *sink, int *found) {
  if (found) *found = 0;
  const char *m = html ? jo_strcasestr(html, "<main") : NULL;
  const char *me = m ? jo_strcasestr(m, "</main>") : NULL;
  if (!m || !me) return -1;
  size_t mlen = (size_t)(me - m);
  char *seg = malloc(mlen + 1);
  if (!seg) return -1;
  memcpy(seg, m, mlen);
  seg[mlen] = 0;
  /* The archive's own heading: without it this is some other page. */
  if (!strstr(seg, "お知らせ")) { free(seg); return -1; }

  int emitted = 0, n = 0;
  const char *cur = seg;
  while ((cur = strstr(cur, "heading05")) != NULL) {
    const char *h2e = jo_strcasestr(cur, "</h2>");
    if (!h2e) break;
    const char *next = strstr(cur + 9, "heading05");
    /* heading: the title div, then the date div inside <span>. */
    size_t hlen = (size_t)(h2e - cur);
    char *head = malloc(hlen + 1);
    if (!head) break;
    memcpy(head, cur, hlen);
    head[hlen] = 0;
    char title_raw[1200] = "", date_raw[80] = "";
    html_tag(head, "div", title_raw, sizeof title_raw);
    const char *sp = jo_strcasestr(head, "<span");
    if (sp) html_tag(sp, "div", date_raw, sizeof date_raw);
    free(head);
    /* body: the accordionContent after THIS heading, never the next one's. */
    char *body = NULL;
    const char *ac = strstr(h2e, "accordionContent");
    if (ac && (!next || ac < next)) {
      const char *gt = strchr(ac, '>');
      const char *ae = gt ? jo_strcasestr(gt, "</div>") : NULL;
      if (gt && ae && (!next || ae < next)) {
        size_t blen = (size_t)(ae - gt - 1);
        char *raw = malloc(blen + 1);
        if (raw) {
          memcpy(raw, gt + 1, blen);
          raw[blen] = 0;
          body = html_strip(raw);
          free(raw);
        }
      }
    }
    char *title = html_strip(title_raw);
    char *date = html_strip(date_raw);
    if (title && date && *title && *date) {
      n++;
      char iso[16] = {0};
      if (strlen(date) >= 10 && date[4] == '/' && date[7] == '/')
        snprintf(iso, sizeof iso, "%.4s-%.2s-%.2s", date, date + 5, date + 8);
      /* title is html_strip()ped from at most 1,199 bytes; date from 79. */
      char key[1400];
      snprintf(key, sizeof key, "dips-notice:%s:%s", date, title);
      cJSON *props = cJSON_CreateObject();
      if (props) {
        cJSON_AddStringToObject(props, "service", "DRONE_REGISTRY");
        cJSON_AddStringToObject(props, "date", date);
        cJSON_AddStringToObject(props, "title", title);
        if (body && *body) cJSON_AddStringToObject(props, "body", body);
        cJSON_AddStringToObject(props, "endpoint", link);
        cJSON_AddBoolToObject(props, "success", 1);
        char *pj = cJSON_PrintUnformatted(props);
        cJSON_Delete(props);
        intel_item it = {0};
        it.remote_key = key;
        it.title = title;
        it.link = link;
        it.summary = (body && *body) ? body : date;
        it.published_at = iso[0] ? iso : NULL;
        it.lang = "ja";
        it.record_type = "drone-registry-notice";
        it.properties_json = pj;
        it.tags_json = "[\"osint-search\",\"DRONE_REGISTRY\",\"notice\"]";
        if (sink->emit(sink, &it) >= 0) emitted++;
        free(pj);
      }
    }
    free(title);
    free(date);
    free(body);
    cur = h2e;
  }
  free(seg);
  if (found) *found = n;
  return emitted;
}

static int run_drone_notices(const source_ctx *ctx, intel_sink *sink) {
  char *body = jo_get(ctx, DIPS_NOTICE_URL, NULL, "DRONE_REGISTRY");
  if (!body) return jo_fail_rc(jo_last_status(), 0);
  int found = 0;
  int emitted = dips_emit_notices(body, DIPS_NOTICE_URL, sink, &found);
  free(body);
  if (emitted < 0) {
    fprintf(stderr, "[DRONE_REGISTRY] no notice list on the page\n");
    return -1;
  }
  fprintf(stderr, "[DRONE_REGISTRY] emitted %d of %d notice(s)\n", emitted,
          found);
  return 0;
}

#include "_source_macros.inc"

DEFR(zoomeye_def, "ZOOMEYE", "ZoomEye Host Search", "ZoomEye ホスト検索", run_zoomeye,
     "cyber", "api", "https://www.zoomeye.org/", "Internet-wide device/banner scan engine for JP (needs ZOOMEYE_API_KEY)", 0);
DEFR(hunter_def, "HUNTER_IO", "Hunter.io Email Finder", "Hunter.io メール検索", run_hunter,
     "cyber", "api", "https://hunter.io/", "Corporate email patterns & verified contacts by domain (needs HUNTER_API_KEY)", 0);
DEFR(radio_def, "RADIO_STATIONS", "Radio Station Licenses", "総務省 無線局等情報検索", run_scrape,
     "telecom", "scraped", "https://www.tele.soumu.go.jp/", "Licensed transmitters: licensee, location, frequency (entity pivot)", 1);
static const source_def drone_def = {
  .id = "DRONE_REGISTRY", .collector = "osint_" "safety",
  .name = "Drone Registry (DIPS)", .name_ja = "無人航空機 登録 (DIPS)",
  .update_interval_sec = 86400, .run = run_drone_notices,
  .kind = SOURCE_KIND_FEED,
  .category = "safety", .type = "scraped",
  .url = "https://www.dips-reg.mlit.go.jp/",
  .description = "DIPS drone registration system notices (date, title and full text from the public notice archive; feed)",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(drone_def)
DEFR(hazmat_def, "HAZMAT_FACILITIES", "Hazmat Facilities", "危険物・高圧ガス施設", run_scrape,
     "infrastructure", "scraped", "https://www.fdma.go.jp/", "Hazardous-material facility locations & operators", 1);
