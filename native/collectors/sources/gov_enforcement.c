/* collectors/osint/sources/gov_enforcement.c
 * OSINT services — regulators naming companies/products: approvals, sanctions,
 * penalties, recalls. All server-rendered .go.jp listing pages → real anchor
 * scrape (links/titles are extracted from the live page; honest empty if the
 * page is shaped differently). One run() dispatches on ctx->source_id. */
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "_jp_osint.inc"

typedef struct { const char *id, *url, *base, *service, *rectype,
                            *href_must; int max; } scrape_row;

/* `href_must` is the substring every emitted anchor's href must contain.
 * It was NULL for all six rows, which meant jo_emit_anchors() harvested the
 * WHOLE page — including the site chrome. Verified before this change:
 *   FSA_ENFORCEMENT with no entity emitted 30 rows of record_type
 *   "fsa-penalty" whose titles were "本文へ移動" (skip-to-content),
 *   "English", "金融庁について" … i.e. the global navigation menu filed as
 *   financial-penalty records; PMDA_APPROVALS pivoted on 承認 emitted the
 *   menu entries 承認審査関連業務 / 承認審査業務（申請、審査等）as
 *   "drug-device-approval" rows.
 * Each value below is the directory that actually holds the regulator's
 * content on that page, taken from an href histogram of the live HTML:
 *   pmda   /review-services/drug-reviews/review-information/p-drugs/  (38 hits)
 *   mhlw   /content/11300000/                                        (916)
 *   mlit   /nega-inf/cgi-bin/                                         (23)
 *   fsa    /status/                                                   (21)
 * CAA and JFTC serve HTTP 403 to this host (WAF), so their values are the
 * documented content paths but are currently unexercised. */
static const scrape_row ROWS[] = {
  { "PMDA_APPROVALS",
    "https://www.pmda.go.jp/review-services/drug-reviews/review-information/p-drugs/0010.html",
    "https://www.pmda.go.jp", "PMDA Approvals", "drug-device-approval",
    "/review-services/drug-reviews/review-information/p-drugs/", 0 },
  { "MHLW_LABOR_VIOLATIONS",
    "https://www.mhlw.go.jp/stf/seisakunitsuite/bunya/koyou_roudou/roudoukijun/anzen/anzeneisei14/index.html",
    "https://www.mhlw.go.jp", "MHLW Labor Violations", "labor-violation",
    "/content/11300000/", 0 },
  { "MLIT_NEGATIVE_INFO",
    "https://www.mlit.go.jp/nega-inf/",
    "https://www.mlit.go.jp", "MLIT Negative Info", "sanctioned-operator",
    "/nega-inf/cgi-bin/", 0 },
  { "CAA_ENFORCEMENT",
    "https://www.caa.go.jp/policies/policy/consumer_transaction/public_notice/",
    "https://www.caa.go.jp", "Consumer Affairs Enforcement", "consumer-penalty",
    "/policies/policy/consumer_transaction/public_notice/", 30 },
  { "FSA_ENFORCEMENT",
    "https://www.fsa.go.jp/status/index.html",
    "https://www.fsa.go.jp", "FSA Enforcement", "fsa-penalty",
    "/status/", 0 },
  { "JFTC_ENFORCEMENT",
    "https://www.jftc.go.jp/houdou/index.html",
    "https://www.jftc.go.jp", "JFTC Enforcement", "antitrust-decision",
    "/houdou/", 30 },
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

#include "_source_macros.inc"

/* The four listing pages whose links answer no entity (measured 2026-12-13):
 * fixed listing pages are scheduled feeds, not entity pivots (rule 3). Their
 * run_scrape() is called with no entity and emits every anchor matching its
 * href_must. CAA and JFTC stay pivots: both returned 403 in the measurement,
 * and a row is not reclassified on a reading taken while its publisher fails
 * (rule 1b). */
#define FEDEF(SYM, ID, NAME, NAMEJA, CAT, URL, DESC) \
  static const source_def SYM = { .id = ID, .collector = "osint_" CAT, .name = NAME, \
    .name_ja = NAMEJA, .update_interval_sec = 86400, .run = run_scrape, \
    .kind = SOURCE_KIND_FEED, \
    .category = CAT, .type = "scraped", .url = URL, .description = DESC, \
    .layer = NULL, .free_tier = 1 }; \
  REGISTER_SOURCE(SYM)

FEDEF(pmda_def, "PMDA_APPROVALS", "PMDA Approvals", "PMDA 承認情報", "health",
    "https://www.pmda.go.jp/", "Approved drugs/devices, applicants & recalls/safety alerts");
FEDEF(mhlw_def, "MHLW_LABOR_VIOLATIONS", "MHLW Labor Violations", "労働基準法令違反公表",
    "government", "https://www.mhlw.go.jp/", "Companies cited for labor-law breaches (\"black company\" list)");
FEDEF(mlit_neg_def, "MLIT_NEGATIVE_INFO", "MLIT Negative Info", "国交省 ネガティブ情報",
    "government", "https://www.mlit.go.jp/", "Sanctioned operators: transport/construction/realty/travel");
DEF(caa_def, "CAA_ENFORCEMENT", "Consumer Affairs Enforcement", "消費者庁 行政処分",
    "government", "https://www.caa.go.jp/", "Enforcement actions against businesses (特商法 etc.)");
FEDEF(fsa_enf_def, "FSA_ENFORCEMENT", "FSA Enforcement", "金融庁 行政処分事例",
    "government", "https://www.fsa.go.jp/", "FSA penalties & registration revocations naming firms");
DEF(jftc_enf_def, "JFTC_ENFORCEMENT", "JFTC Enforcement", "公取委 排除措置・課徴金",
    "government", "https://www.jftc.go.jp/", "Cartel/antitrust decisions & surcharge orders naming companies");
