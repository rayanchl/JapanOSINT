/* collectors/osint/sources/geo_property.c
 * OSINT services — land, parcels & property.
 *   • Cadastral parcels — 法務省 登記所備付地図 (free G-spatial dataset index).
 *   • chikamap          — 全国地価マップ (固定資産税評価額) index.
 *   • rosenka           — 国税庁 相続税路線価 prefecture index.
 *   • GSI historical    — 旧版地図・空中写真 index.
 *   • Real-property registry — 登記情報提供サービス (paid; TOUKI_API_KEY).
 *   • Zenrin jūtaku-chizu    — building-level maps (paid; ZENRIN_API_KEY).
 * Real fetch or honest empty; paid sources gate on their key. */
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "_jp_osint.inc"
#include "_credential_notice.inc"  /* key gates file a needs-credential notice */

typedef struct { const char *id, *url, *base, *service, *rectype,
                         *href_must; int max; } scrape_row;
static const scrape_row ROWS[] = {
  { "CADASTRAL_PARCELS", "https://front.geospatial.jp/moj-chizu-shp-download/",
    "https://front.geospatial.jp", "Cadastral Parcels", "cadastral-dataset",
    NULL, 30 },
  { "CHIKAMAP", "https://www.chikamap.jp/chikamap/Portal",
    "https://www.chikamap.jp", "Chikamap Land Values", "assessed-land-value",
    NULL, 30 },
  /* ROSENKA is a scheduled feed (2026-12-13): the root page lists the year
   * indexes (main_r07/index.htm ...) and the current year's 47 prefecture
   * pages (pref_frm.htm under each region); href_must keeps the site chrome out. */
  { "ROSENKA", "https://www.rosenka.nta.go.jp/",
    "https://www.rosenka.nta.go.jp/", "Inheritance-tax Roadside Values", "rosenka",
    "main_", 0 },
  { "GSI_HISTORICAL", "https://mapps.gsi.go.jp/maplibSearch.do",
    "https://mapps.gsi.go.jp", "GSI Historical Maps/Aerial", "historical-imagery",
    NULL, 30 },
};
static int run_scrape(const source_ctx *ctx, intel_sink *sink) {
  for (size_t i = 0; i < sizeof ROWS / sizeof ROWS[0]; i++) {
    if (strcmp(ctx->source_id, ROWS[i].id) != 0) continue;
    const char *q = (ctx->entity && *ctx->entity) ? ctx->entity : NULL;
    /* A failed fetch is filed as a record AND returns -1 (rule 1): a
     * scheduled run of this page must not read as a clean empty run. */
    int failed = 0;
    jo_emit_anchors_ex(ctx, sink, ROWS[i].url, ROWS[i].href_must, ROWS[i].service,
                       ROWS[i].rectype, ROWS[i].base, q, ROWS[i].max, ROWS[i].id,
                       &failed);
    return failed ? -1 : 0;
  }
  return -1;
}

static int run_touki(const source_ctx *ctx, intel_sink *sink) {
  (void)sink;
  if (!jo_env("TOUKI_API_KEY")) return jo_needs_credential(sink, ctx->source_id ? ctx->source_id : "touki", "touki", (const char *const[]){"TOUKI_API_KEY", NULL}, NULL, NULL);
  fprintf(stderr, "[touki] key present but endpoint not provisioned\n");
  return 0;
}
static int run_zenrin(const source_ctx *ctx, intel_sink *sink) {
  (void)sink;
  if (!jo_env("ZENRIN_API_KEY")) return jo_needs_credential(sink, ctx->source_id ? ctx->source_id : "zenrin", "zenrin", (const char *const[]){"ZENRIN_API_KEY", NULL}, NULL, NULL);
  fprintf(stderr, "[zenrin] key present but endpoint not provisioned\n");
  return 0;
}

#include "_source_macros.inc"

/* Scheduled feed (no entity): year and prefecture index pages. */
#define FEDEFR(SYM, ID, NAME, NAMEJA, RUN, CAT, TYPE, URL, DESC, FREE) \
  static const source_def SYM = { .id = ID, .collector = "osint_" CAT, .name = NAME, \
    .name_ja = NAMEJA, .update_interval_sec = 86400, .run = RUN, \
    .kind = SOURCE_KIND_FEED, \
    .category = CAT, .type = TYPE, .url = URL, .description = DESC, \
    .layer = NULL, .free_tier = FREE }; \
  REGISTER_SOURCE(SYM)

DEFR(cadastral_def, "CADASTRAL_PARCELS", "Cadastral Parcels", "登記所備付地図データ", run_scrape,
     "geospatial", "dataset", "https://front.geospatial.jp/", "Nationwide cadastral parcel polygons (free MOJ release)", 1);
DEFR(chikamap_def, "CHIKAMAP", "Chikamap Land Values", "全国地価マップ", run_scrape,
     "economy", "scraped", "https://www.chikamap.jp/", "Parcel-level assessed land values (固定資産税評価額)", 1);
FEDEFR(rosenka_def, "ROSENKA", "Inheritance-tax Roadside Values", "相続税路線価", run_scrape,
     "economy", "scraped", "https://www.rosenka.nta.go.jp/", "Inheritance-tax roadside land values: year and prefecture index pages (feed)", 1);
DEFR(gsihist_def, "GSI_HISTORICAL", "GSI Historical Maps", "国土地理院 旧版地図・空中写真", run_scrape,
     "geospatial", "scraped", "https://mapps.gsi.go.jp/", "Historical maps & aerial photography for change detection", 1);
DEFR(touki_def, "REALPROPERTY_REGISTRY", "Real-property Registry", "不動産登記情報提供サービス", run_touki,
     "economy", "api", "https://www.touki.or.jp/", "Real-property ownership, mortgages, liens (paid; needs TOUKI_API_KEY)", 0);
DEFR(zenrin_def, "ZENRIN_JUTAKU", "Zenrin Residential Maps", "ゼンリン住宅地図", run_zenrin,
     "geospatial", "api", "https://www.zenrin.co.jp/", "Building-level maps with occupant names (paid; needs ZENRIN_API_KEY)", 0);
