/* collectors/sources/derived_conflict_zones.c
 * Conflict zones computed from the conflict EVENTS the engine already stored
 * (GDELT material-conflict events, UCDP GED Candidate, ACLED) — gridded event
 * density over a trailing window, see core/conflict_zones.h for the filters
 * and the method, which every record carries verbatim.
 *
 * This replaces OSIRIS's hand-placed conflict anchors and hard-coded
 * headlines: a zone exists here only because measured events fell in it, its
 * size is the grid cells they fell in, and its headlines are stored news rows
 * geotagged inside those cells.
 *
 * It makes no request: url is an internal sentinel. A run is a SNAPSHOT —
 * zones that stop qualifying are retired by ctx->supersede with the previous
 * complete run's start as the cut (the deepstate-frontlines pattern, for the
 * same reason: the scheduler flushes this run's writes after run() returns).
 * A run that read no events supersedes nothing and stores nothing, so an
 * empty input never wipes the map.
 *
 * ENV: CONFLICT_ZONE_WINDOW_DAYS (default 7, 1..90),
 *      CONFLICT_ZONE_MIN_EVENTS (default 5, 1..10000). The grid is 0.5°. */
#include "lib/jocore.h"
#include "source.h"
#include "lib/geojson.h"
#include "lib/joenv.h"
#include "core/conflict_zones.h"
#include <stdio.h>
#include <time.h>

#define CZ_ID "conflict-zones-derived"

static int run(const source_ctx *ctx, intel_sink *sink) {
  if (!ctx->db) return -1;
  long long cycle_start = (long long)time(NULL);
  cz_params p;
  cz_params_default(&p);
  p.window_days = jo_env_int("CONFLICT_ZONE_WINDOW_DAYS", 7, 1, 90);
  p.min_events = jo_env_int("CONFLICT_ZONE_MIN_EVENTS", 5, 1, 10000);
  cz_stats st;
  cJSON *feats = cz_build(ctx->db, &p, &st);
  if (!feats) return -1;
  fprintf(stderr, "[" CZ_ID "] %ld events read (gdelt %ld, ucdp %ld, acled %ld), "
          "%d hot cells, %d zones\n", st.events_read, st.by_source[0], st.by_source[1],
          st.by_source[2], st.hot_cells, st.zones);
  long long prev = 0;
  if (ctx->resume_in) sscanf(ctx->resume_in, "s=%lld", &prev);
  if (st.events_read > 0 && prev > 0 && ctx->supersede) {
    long long del = ctx->supersede(ctx, prev);
    if (del > 0) fprintf(stderr, "[" CZ_ID "] retired %lld zones of earlier runs\n", del);
  }
  /* The core builder states each feature's geo_precision ("grid-cell",
   * "country-outline …"); a feature without one would read as exact. */
  { cJSON *f_; int bare_ = 0;
    cJSON_ArrayForEach(f_, feats) {
      cJSON *p_ = cJSON_GetObjectItem(f_, "properties");
      if (!p_ || !cJSON_GetObjectItem(p_, "geo_precision")) bare_++;
    }
    if (bare_) fprintf(stderr, "[%s] %d features lack geo_precision\n", ctx->source_id, bare_); }
  int n = cJSON_GetArraySize(feats) ? geojson_emit_features(sink, CZ_ID, feats) : 0;
  int total = cJSON_GetArraySize(feats);
  cJSON_Delete(feats);
  if (n < 0) return -1;
  if (ctx->resume_out) {
    char tok[40];
    snprintf(tok, sizeof tok, "s=%lld", (st.events_read > 0 && n == total) ? cycle_start : prev);
    if (st.events_read > 0 || prev > 0) ctx->resume_out(ctx, tok);
  }
  return 0;
}

static const source_def derived_conflict_zones_def = {
  .id = CZ_ID, .collector = "intelligence",
  .name = "Conflict zones (gridded density of stored conflict events)",
  .name_ja = "紛争ゾーン（保存済み紛争イベントの格子密度）",
  .update_interval_sec = 3600, .run = run,
  .category = "defense", .type = "dataset", .url = "internal://derived/conflict-zones",
  .description = "Zones where stored conflict events concentrate over the trailing 7 days: "
                 "GDELT material-conflict events placed at a city or landmark, UCDP GED "
                 "Candidate and ACLED events, binned on a 0.5-degree grid; cells with at least "
                 "5 events that touch form a zone. Every zone carries its event count, date "
                 "range, per-source counts, the method, sample event uids and the stored news "
                 "rows geotagged inside it.",
  .license = "Derived from GDELT (open), UCDP (CC BY 4.0) and ACLED (terms of use) records.",
  .free_tier = 1,
};
REGISTER_SOURCE(derived_conflict_zones_def)
