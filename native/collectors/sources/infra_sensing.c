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
 * does publish is a server-rendered notice list (newsLists: date + title).
 * The feed emits those real notices and nothing else. */
static int run_drone_notices(const source_ctx *ctx, intel_sink *sink) {
  static const char *const URL = "https://www.dips-reg.mlit.go.jp/drs/";
  char *body = jo_get(ctx, URL, NULL, "DRONE_REGISTRY");
  if (!body) return jo_fail_rc(jo_last_status(), 0);
  const char *nl = strstr(body, "newsLists");
  const char *ul = nl ? strstr(nl, "<ul>") : NULL;
  const char *ue = ul ? strstr(ul, "</ul>") : NULL;
  if (!ul || !ue || ue <= ul) {
    fprintf(stderr, "[DRONE_REGISTRY] no notice list on the page\n");
    free(body);
    return -1;
  }
  char *seg = malloc((size_t)(ue - ul) + 1);
  if (!seg) { free(body); return -1; }
  memcpy(seg, ul, (size_t)(ue - ul));
  seg[ue - ul] = 0;
  free(body);

  int emitted = 0;
  const char *cur = seg, *inner = NULL;
  int ilen = 0;
  while ((cur = html_block(cur, "li", &inner, &ilen)) != NULL) {
    if (ilen <= 0) continue;
    char *li = malloc((size_t)ilen + 1);
    if (!li) break;
    memcpy(li, inner, (size_t)ilen);
    li[ilen] = 0;
    char date_raw[80] = "", title_raw[1200] = "";
    int hd = html_tag(li, "div", date_raw, sizeof date_raw);
    int ht = html_tag(li, "p", title_raw, sizeof title_raw);
    char *date = hd ? html_strip(date_raw) : NULL;
    char *title = ht ? html_strip(title_raw) : NULL;
    free(li);
    if (date && title && *date && *title) {
      char iso[16] = {0};
      if (strlen(date) >= 10 && date[4] == '/' && date[7] == '/')
        snprintf(iso, sizeof iso, "%.4s-%.2s-%.2s", date, date + 5, date + 8);
      char key[220];
      snprintf(key, sizeof key, "dips-notice:%s:%.140s", date, title);
      cJSON *props = cJSON_CreateObject();
      if (props) {
        cJSON_AddStringToObject(props, "service", "DRONE_REGISTRY");
        cJSON_AddStringToObject(props, "date", date);
        cJSON_AddStringToObject(props, "title", title);
        cJSON_AddStringToObject(props, "endpoint", URL);
        cJSON_AddBoolToObject(props, "success", 1);
        char *pj = cJSON_PrintUnformatted(props);
        cJSON_Delete(props);
        intel_item it = {0};
        it.remote_key = key;
        it.title = title;
        it.link = URL;
        it.summary = date;
        it.published_at = iso[0] ? iso : NULL;
        it.lang = "ja";
        it.record_type = "drone-registry-notice";
        it.properties_json = pj;
        it.tags_json = "[\"osint-search\",\"DRONE_REGISTRY\",\"notice\"]";
        if (sink->emit(sink, &it) >= 0) emitted++;
        free(pj);
      }
    }
    free(date);
    free(title);
  }
  free(seg);
  fprintf(stderr, "[DRONE_REGISTRY] emitted %d notice(s)\n", emitted);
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
  .description = "DIPS drone registration system notices (date and title; public portal feed)",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(drone_def)
DEFR(hazmat_def, "HAZMAT_FACILITIES", "Hazmat Facilities", "危険物・高圧ガス施設", run_scrape,
     "infrastructure", "scraped", "https://www.fdma.go.jp/", "Hazardous-material facility locations & operators", 1);
