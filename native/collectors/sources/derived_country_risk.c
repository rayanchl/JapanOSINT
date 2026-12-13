/* collectors/sources/derived_country_risk.c
 * One record per country with the published risk indicators the engine
 * stored (INFORM Risk, World Bank WGI, U.S. travel advisory level) on the
 * country's Natural Earth outline — the country-risk choropleth. The
 * assembly and its rules are core/country_risk.h; no number here is set by
 * hand and there is no composite score.
 *
 * It makes no request (internal sentinel URL). A country's record is keyed
 * by its alpha-2, so a re-run updates it in place; a run that read no input
 * rows stores nothing. */
#include "lib/jocore.h"
#include "source.h"
#include "lib/geojson.h"
#include "core/country_risk.h"
#include <stdio.h>

#define CR_ID "country-risk-indicators"

static int run(const source_ctx *ctx, intel_sink *sink) {
  if (!ctx->db) return -1;
  cr_stats st;
  cJSON *feats = cr_build(ctx->db, &st);
  if (!feats) return -1;
  /* The core builder states each feature's geo_precision ("grid-cell",
   * "country-outline …"); a feature without one would read as exact. */
  { cJSON *f_; int bare_ = 0;
    cJSON_ArrayForEach(f_, feats) {
      cJSON *p_ = cJSON_GetObjectItem(f_, "properties");
      if (!p_ || !cJSON_GetObjectItem(p_, "geo_precision")) bare_++;
    }
    if (bare_) fprintf(stderr, "[%s] %d features lack geo_precision\n", ctx->source_id, bare_); }
  int n = cJSON_GetArraySize(feats) ? geojson_emit_features(sink, CR_ID, feats) : 0;
  fprintf(stderr, "[" CR_ID "] read inform=%ld wgi=%ld advisories=%ld (no alpha-2: %d); "
          "mofa risk notices=%ld mapped=%d (calling codes from countryInfo: %d); "
          "%d countries, emitted %d\n", st.inform_rows, st.wgi_rows, st.advisory_rows,
          st.unmatched, st.mofa_rows, st.mofa_mapped, st.phone_codes, st.countries, n);
  /* Rule 2, in-band: MOFA notices read but not placed on a country, and why. */
  int mofa_left = st.mofa_shared_code + st.mofa_no_code + st.mofa_multi_country;
  if (mofa_left > 0 || (st.mofa_rows > 0 && st.phone_codes == 0)) {
    cJSON *ex = cJSON_CreateObject();
    cJSON_AddNumberToObject(ex, "mofa_shared_calling_code", st.mofa_shared_code);
    cJSON_AddNumberToObject(ex, "mofa_code_no_country", st.mofa_no_code);
    cJSON_AddNumberToObject(ex, "mofa_multi_country_notice", st.mofa_multi_country);
    cJSON_AddNumberToObject(ex, "countryinfo_phone_codes", st.phone_codes);
    jo_truncation_notice_ex(sink, CR_ID, "mofa-risk-unmapped", st.mofa_mapped, st.mofa_rows,
      st.phone_codes == 0
        ? "no GeoNames countryInfo rows stored (world-geonames-places has not run): "
          "MOFA country codes cannot be mapped"
        : "MOFA risk notices whose calling-code country number is shared by several "
          "countries (+1, +7: the notice names its country in Japanese, the stored "
          "countryInfo in English, so nothing citable decides it), matches no country, "
          "or whose notice names several countries are not placed",
      "a citable Japanese-name -> ISO 3166 table would decide the shared codes", ex);
  }
  cJSON_Delete(feats);
  return n < 0 ? -1 : 0;
}

static const source_def derived_country_risk_def = {
  .id = CR_ID, .collector = "intelligence",
  .name = "Country risk indicators (INFORM, WGI, U.S. and Japan advisories) by country",
  .name_ja = "国別リスク指標（INFORM・WGI・米国渡航勧告）",
  .update_interval_sec = 21600, .run = run,
  .category = "safety", .type = "dataset", .url = "internal://derived/country-risk",
  .description = "Per country, the newest stored reading of each published risk indicator — "
                 "INFORM Risk and its three dimensions (EC JRC), the six World Bank WGI "
                 "estimates, and the U.S. State Department advisory level — each with its "
                 "year or edition, source and record uid, on the Natural Earth country "
                 "outline. No composite score is computed.",
  .license = "Derived from INFORM (EC JRC), World Bank WGI (CC BY 4.0) and U.S. State "
             "Department (public domain) records; outlines Natural Earth (public domain).",
  .free_tier = 1,
};
REGISTER_SOURCE(derived_country_risk_def)
