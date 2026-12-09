/* collectors/sources/vehicles_world.c
 * OSINT services — vehicles / aircraft / vessels registries & inspections.
 * On-demand entity pivot (ctx->entity = a VIN, an N-number, an IMO/vessel name,
 * or a ship/company name) against the REAL public endpoints published by the
 * respective authorities. One run() dispatches on ctx->source_id.
 *
 *   NHTSA_VIN      US NHTSA vPIC — decode a 17-char VIN (keyless JSON API):
 *                  vpic.nhtsa.dot.gov/api/vehicles/decodevin/<vin>?format=json.
 *                  Emits one intel_item per decoded VIN (make/model/year/…).
 *   FAA_REGISTRY   FAA civil aircraft registry — scrape the N-number inquiry
 *                  result page (registry.faa.gov) for a tail number.
 *   PARIS_MOU_PSC  Paris MoU port-state-control inspection search (parismou.org).
 *   TOKYO_MOU_PSC  Tokyo MoU port-state-control inspection search (tokyo-mou.org).
 *   USCG_PSIX      US Coast Guard PSIX vessel search (cgmix.uscg.mil).
 *
 * HONESTY: every path REAL-fetches. NHTSA is a documented keyless JSON API and
 * emits only parsed fields. The four scrape sources hit the authoritative
 * public result/listing pages and emit only anchors/fields actually extracted
 * from the returned HTML; JS-only / POST-only / anti-bot pages simply yield 0
 * (honest empty). Nothing is ever synthesized. No entity → honest empty. */
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "_jp_osint.inc"

/* ---- NHTSA vPIC VIN decode (keyless JSON) ------------------------------- *
 * decodevin returns { "Results": [ { "Variable": "...", "Value": "...",
 * "ValueId": "..." }, ... ] } — one row per decodable attribute. We collect
 * the non-empty rows into a single intel_item keyed by the VIN. Only genuine
 * decoded values are emitted; if the API returns no usable values, empty. */
/* NHTSA_VIN runs VEHICLE_LOOKUP's decode (vehicle_lookup.c) since 2026-12-07:
 * the two rows asked vPIC the same question through two copies — this one
 * decodevin (one row per variable), that one decodevinvalues (one flat
 * object) — and the flat copy is the one kept, now storing every field
 * (docs/osintsaas-port-audit-2026-12-07.tsv). Partial VINs (5..16) are still
 * decoded; recalls and complaints stay VEHICLE_LOOKUP's. */
int jo_vin_decode_run(const source_ctx *ctx, intel_sink *sink, const char *svc, int chain);
static int nhtsa_vin(const source_ctx *ctx, intel_sink *sink, const char *vin) {
  (void)vin;
  return jo_vin_decode_run(ctx, sink, "NHTSA_VIN", 0);
}

/* ---- generic scrape helper: fetch a result page and emit its anchors ---- *
 * Wraps jo_emit_anchors with a UA header path by fetching ourselves would be
 * redundant — jo_emit_anchors already fetches. It hits the authoritative
 * server-rendered result URL and echoes real <a> hits; JS/POST-only pages
 * yield 0 (honest empty). */

/* Paris MoU — inspection search. The public search accepts a ship IMO or name
 * as a GET query on the inspection-search endpoint. */
static int paris_mou(const source_ctx *ctx, intel_sink *sink, const char *q) {
  char *enc = jo_urlencode(q);
  if (!enc) return 0;
  char url[768];
  snprintf(url, sizeof url,
    "https://www.parismou.org/inspection-search/inspection-search?query=%s", enc);
  free(enc);
  int e = jo_emit_anchors(ctx, sink, url, "/inspection", "PARIS_MOU_PSC",
                          "psc-inspection", "https://www.parismou.org", q,
                          40, "PARIS_MOU_PSC");
  return e;
}

/* Tokyo MoU — PSC inspection / detention search. */
static int tokyo_mou(const source_ctx *ctx, intel_sink *sink, const char *q) {
  char *enc = jo_urlencode(q);
  if (!enc) return 0;
  char url[768];
  snprintf(url, sizeof url,
    "https://www.tokyo-mou.org/inspections_detentions/psc_database.php?keyword=%s", enc);
  free(enc);
  int e = jo_emit_anchors(ctx, sink, url, NULL, "TOKYO_MOU_PSC",
                          "psc-inspection", "https://www.tokyo-mou.org", q,
                          40, "TOKYO_MOU_PSC");
  return e;
}

/* FAA civil aircraft registry — N-number inquiry result page.
 *
 * audit-09: this used jo_emit_anchors(href_must=NULL, query=NULL), i.e. it
 * emitted EVERY <a> on the page. The FAA result page has no per-aircraft
 * anchors at all, so what actually got stored were 27 site-navigation links
 * ("United States Department of Transportation", "/AircraftInquiry/…") —
 * chrome, not registrations — and it did that for any entity, including
 * "Toyota", which is not a tail number.
 *
 * The registration itself lives in <td data-label="Field">value</td> pairs.
 * Parse those into ONE aircraft-registration row, and refuse a non-N-number
 * entity with an honest empty. */

/* trim leading/trailing whitespace in place */
static char *faa_trim(char *s) {
  while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
  size_t n = strlen(s);
  while (n && (s[n-1]==' '||s[n-1]=='\t'||s[n-1]=='\r'||s[n-1]=='\n')) s[--n]=0;
  return s;
}

/* N-number: 'N' + 1..5 alphanumerics (the entity may omit the N). */
static int faa_nnumber_ok(const char *q) {
  const char *p = q;
  if (*p == 'N' || *p == 'n') p++;
  size_t n = strlen(p);
  if (n < 1 || n > 5) return 0;
  for (; *p; p++) if (!isalnum((unsigned char)*p)) return 0;
  return 1;
}

static int faa_registry(const source_ctx *ctx, intel_sink *sink, const char *q) {
  if (!faa_nnumber_ok(q)) {
    fprintf(stderr, "[FAA_REGISTRY] entity is not an N-number: %s\n", q);
    return 0;                                   /* honest empty */
  }
  const char *nn = q;
  if ((*nn == 'N' || *nn == 'n')) nn++;
  char *enc = jo_urlencode(nn);
  if (!enc) return 0;
  char url[768];
  snprintf(url, sizeof url,
    "https://registry.faa.gov/AircraftInquiry/Search/NNumberResult?NNumbertxt=%s", enc);
  free(enc);

  char *html = jo_get(ctx, url, NULL, "FAA_REGISTRY");
  if (!html) return jo_fail_rc(jo_last_status(), 0);

  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", "FAA_REGISTRY");
  char nbuf[16]; snprintf(nbuf, sizeof nbuf, "N%s", nn);
  cJSON_AddStringToObject(props, "n_number", nbuf);
  int fields = 0;
  char mfr[128] = {0}, model[128] = {0}, status[64] = {0};
  for (const char *p = html; (p = strstr(p, "data-label=\"")) != NULL; ) {
    p += 12;
    const char *le = strchr(p, '"');
    if (!le) break;
    size_t llen = (size_t)(le - p);
    if (llen == 0 || llen > 63) { p = le + 1; continue; }   /* label-less cell */
    char label[64]; snprintf(label, sizeof label, "%.*s", (int)llen, p);
    const char *gt = strchr(le, '>');
    const char *end = gt ? strstr(gt, "</td>") : NULL;
    if (!gt || !end) { p = le + 1; continue; }
    size_t vlen = (size_t)(end - (gt + 1));
    if (vlen > 500) vlen = 500;
    char value[512]; snprintf(value, sizeof value, "%.*s", (int)vlen, gt + 1);
    char *v = faa_trim(value);
    p = end + 5;
    if (!*v || strchr(v, '<')) continue;         /* nested markup → not a value */
    if (cJSON_GetObjectItem(props, label)) continue;
    cJSON_AddStringToObject(props, label, v);
    fields++;
    if (!strcmp(label, "Manufacturer Name")) snprintf(mfr, sizeof mfr, "%s", v);
    else if (!strcmp(label, "Model"))        snprintf(model, sizeof model, "%s", v);
    else if (!strcmp(label, "Status"))       snprintf(status, sizeof status, "%s", v);
  }
  free(html);
  if (fields == 0) {                             /* no such registration */
    cJSON_Delete(props);
    fprintf(stderr, "[FAA_REGISTRY] no registration fields for %s\n", nbuf);
    return 0;
  }
  cJSON_AddBoolToObject(props, "success", 1);
  char *pj = cJSON_PrintUnformatted(props);

  char title[400];
  snprintf(title, sizeof title, "%s — %s %s%s%s%s", nbuf,
           mfr[0] ? mfr : "aircraft", model,
           status[0] ? " (" : "", status[0] ? status : "",
           status[0] ? ")" : "");
  char body[256];
  snprintf(body, sizeof body,
           "FAA civil aircraft registry record for %s (%d fields)", nbuf, fields);

  intel_item it = {0};
  it.remote_key   = nbuf;
  it.title        = title;
  it.body         = body;
  it.summary      = body;
  it.link         = url;
  it.lang         = "en";
  it.record_type  = "aircraft-registration";
  it.properties_json = pj ? pj : "{}";
  it.tags_json    = "[\"osint-search\",\"aircraft\",\"FAA_REGISTRY\"]";
  int e = (sink->emit(sink, &it) >= 0) ? 1 : 0;
  free(pj); cJSON_Delete(props);
  fprintf(stderr, "[FAA_REGISTRY] emitted %d (%d fields)\n", e, fields);
  return e;
}

/* US Coast Guard PSIX vessel search (cgmix.uscg.mil). The web search results
 * page lists matched vessels as anchors to vessel-summary pages. */
static int uscg_psix(const source_ctx *ctx, intel_sink *sink, const char *q) {
  char *enc = jo_urlencode(q);
  if (!enc) return 0;
  char url[768];
  snprintf(url, sizeof url,
    "https://cgmix.uscg.mil/PSIX/PSIXSearch.aspx?VesselName=%s", enc);
  free(enc);
  int e = jo_emit_anchors(ctx, sink, url, "Vessel", "USCG_PSIX",
                          "vessel-record", "https://cgmix.uscg.mil", q,
                          40, "USCG_PSIX");
  return e;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int rc = 0;   /* a helper's -1 = refused/unparsable fetch (2026-11-07) */
  const char *q = (ctx->entity && *ctx->entity) ? ctx->entity : NULL;
  if (!q) return 0;   /* audit-09: no pivot is an honest empty, not an error */

  const char *id = ctx->source_id;
  if      (!strcmp(id, "NHTSA_VIN"))     rc = nhtsa_vin(ctx, sink, q);
  else if (!strcmp(id, "FAA_REGISTRY"))  rc = faa_registry(ctx, sink, q);
  else if (!strcmp(id, "PARIS_MOU_PSC")) rc = paris_mou(ctx, sink, q);
  else if (!strcmp(id, "TOKYO_MOU_PSC")) rc = tokyo_mou(ctx, sink, q);
  else if (!strcmp(id, "USCG_PSIX"))     rc = uscg_psix(ctx, sink, q);
  else return -1;
  return rc < 0 ? -1 : 0;   /* honest empty 0, refused fetch -1 */
}

#define VEH_DEF(SYM, ID, NAME, NAMEJA, TYPE, URL, DESC) \
  static const source_def SYM = { .id = ID, .collector = "osint_" "transport", .name = NAME, \
    .name_ja = NAMEJA, .update_interval_sec = 0, .run = run, \
    .category = "transport", .type = TYPE, .url = URL, .description = DESC, \
    .layer = NULL, .free_tier = 1 }; \
  REGISTER_SOURCE(SYM)

VEH_DEF(veh_nhtsa_def, "NHTSA_VIN", "NHTSA VIN Decoder", "NHTSA VIN デコーダ",
  "api", "https://vpic.nhtsa.dot.gov/decoder/",
  "US NHTSA vPIC — decode a 17-char VIN into make/model/year/plant (keyless JSON API)");
VEH_DEF(veh_faa_def, "FAA_REGISTRY", "FAA Aircraft Registry", "FAA 航空機登録",
  "scraped", "https://registry.faa.gov/AircraftInquiry/",
  "FAA civil aircraft registry — N-number inquiry result scrape");
VEH_DEF(veh_paris_def, "PARIS_MOU_PSC", "Paris MoU PSC Inspections", "パリMOU PSC 検査",
  "scraped", "https://www.parismou.org/inspection-search",
  "Paris MoU port-state-control inspection search scrape (ship IMO/name)");
VEH_DEF(veh_tokyo_def, "TOKYO_MOU_PSC", "Tokyo MoU PSC Inspections", "東京MOU PSC 検査",
  "scraped", "https://www.tokyo-mou.org/inspections_detentions/",
  "Tokyo MoU port-state-control inspection/detention search scrape");
VEH_DEF(veh_uscg_def, "USCG_PSIX", "USCG PSIX Vessel Search", "USCG PSIX 船舶検索",
  "scraped", "https://cgmix.uscg.mil/PSIX/",
  "US Coast Guard PSIX vessel record search scrape (vessel name)");
