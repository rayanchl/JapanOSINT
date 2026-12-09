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
          "%d countries, emitted %d\n", st.inform_rows, st.wgi_rows, st.advisory_rows,
          st.unmatched, st.countries, n);
  cJSON_Delete(feats);
  return n < 0 ? -1 : 0;
}

static const source_def derived_country_risk_def = {
  .id = CR_ID, .collector = "intelligence",
  .name = "Country risk indicators (INFORM, WGI, U.S. advisories) by country",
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
