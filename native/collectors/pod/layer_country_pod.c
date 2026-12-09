/* layer_country_pod.c — refresh geo_country_tally (core/layer_country.h).
 *
 * GET /api/layers gives each layer the countries its geocoded records fall in
 * and a `global` flag. Resolving every row's country per request would be a
 * polygon test per row on every listing; this `_maint` pod does it once per
 * cadence instead (one GROUP BY over the geocoded rows, 0.01° cells, each cell
 * resolved once) and the listing reads the small result table. Until the pod
 * has run once the table is empty and every layer says basis "none"/"id-prefix"
 * — unmeasured, not invented. */
#include "source.h"
#include "core/layer_country.h"
#include <stdio.h>

static int pod_run(const source_ctx *ctx, intel_sink *sink) {
  (void)sink;
  if (!ctx || !ctx->db) return 0;
  long cells = 0, rows = 0;
  if (layer_country_refresh(ctx->db, &cells, &rows) != 0) return -1;
  fprintf(stderr, "[layer-country] %ld cells resolved, %ld tally rows\n", cells, rows);
  return 0;
}

static const source_def layer_country_tally_def = {
  .id = "layer-country-tally", .collector = "_maint", .kind = SOURCE_KIND_POD,
  .name = "Layer country tally (point-in-country over geocoded rows)",
  .name_ja = "レイヤー国別集計",
  .update_interval_sec = 21600, .run = pod_run,
  .category = "maintenance" };
REGISTER_SOURCE(layer_country_tally_def)
