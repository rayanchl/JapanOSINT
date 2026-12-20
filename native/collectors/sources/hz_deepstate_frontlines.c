/* collectors/sources/hz_deepstate_frontlines.c
 * DeepStateMap.Live — the latest published snapshot of the war map of Ukraine:
 * occupied / liberated / unknown-status areas (Polygons) and the map's point
 * markers (airfields, air bases, attack directions, notes).
 *
 * Endpoint (keyless): https://deepstatemap.live/api/history/last
 *   { "id": <snapshot epoch s>, "datetime": "07.12 o 22:58",
 *     "map": { FeatureCollection } }
 * Measured 2026-12-09: 628 KB, 525 features (125 Polygon, 400 Point); one
 * request returns the whole snapshot, there is nothing to page.
 *
 * Every feature is emitted with ALL its upstream properties (style hashes,
 * fill/stroke, icon, description) plus what the `name` field encodes:
 *   "<Ukrainian> /// <English> /// geoJSON.<kind>.<slug>"
 * → name_uk, name_en, geo_key ("geoJSON.status.occupied"), and `status`, the
 * key's last segment for area features ("occupied", "unknown", …). A point
 * feature's `status` is "marker" unless its key says otherwise. Nothing is
 * renamed away; `name` stays as published.
 *
 * GEOMETRY (R2) is the upstream's own Polygon / Point, Z dropped by nothing
 * (lib/geojson stores the geometry verbatim and picks an on-geometry
 * representative point). No coordinate is invented.
 *
 * IDENTITY. Features carry no id. A point's geo_key ("geoJSON.airport.x") is
 * stable across snapshots and becomes `uid`; an area has no stable name (dozens
 * share "geoJSON.status.unknown"), so lib/geojson's content hash identifies it
 * — a redrawn area is a new record.
 *
 * SNAPSHOT. The map is a sequence of editions, each replacing the last.
 * ctx->supersede (core/supersede.c, the mechanism hpengine's `snapshot` rows
 * use) deletes this source's records not seen by the last COMPLETE run (its
 * start is kept as the resume token "s=<epoch>"), so the map shows the
 * current front, not every front ever drawn on top of each other — see the
 * comment in run() for why the cut is the previous run, not this one. Records an analyst referenced (case,
 * annotation, evidence) are kept by supersede itself. A failed or empty fetch
 * supersedes nothing.
 *
 * Licence: DeepStateMap.Live public map; attribution "DeepStateMap.Live". */
#include "lib/jocore.h"
#include "source.h"
#include "lib/feedlib.h"
#include "lib/geojson.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define DS_URL "https://deepstatemap.live/api/history/last"
#define DS_ID  "deepstate-frontlines"

/* Copy [s, s+n) trimmed of ASCII space and the U+00A0 NBSP DeepState pads
 * its name parts with. Caller frees. */
static char *ds_trim(const char *s, size_t n) {
  for (;;) {
    if (n && (*s == ' ' || *s == '\t')) { s++; n--; continue; }
    if (n >= 2 && (unsigned char)s[0] == 0xC2 && (unsigned char)s[1] == 0xA0) { s += 2; n -= 2; continue; }
    break;
  }
  for (;;) {
    if (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) { n--; continue; }
    if (n >= 2 && (unsigned char)s[n - 2] == 0xC2 && (unsigned char)s[n - 1] == 0xA0) { n -= 2; continue; }
    break;
  }
  char *o = malloc(n + 1);
  if (!o) return NULL;
  memcpy(o, s, n); o[n] = 0;
  return o;
}

/* Split `name` on "///" and add name_uk / name_en / geo_key / status. */
static void ds_name_fields(cJSON *p, int is_point) {
  const char *name = jo_sv(p, "name");
  char *parts[6] = {0};
  int np = 0;
  if (name) {
    const char *s = name;
    while (np < 6) {
      const char *d = strstr(s, "///");
      size_t n = d ? (size_t)(d - s) : strlen(s);
      char *t = ds_trim(s, n);
      if (t && t[0]) parts[np++] = t; else free(t);
      if (!d) break;
      s = d + 3;
    }
  }
  const char *key = NULL;
  int ki = -1;
  for (int i = 0; i < np; i++)
    if (strncmp(parts[i], "geoJSON.", 8) == 0) { key = parts[i]; ki = i; }
  const char *rest[6]; int nr = 0;
  for (int i = 0; i < np; i++) if (i != ki) rest[nr++] = parts[i];
  if (nr > 0) cJSON_AddStringToObject(p, "name_uk", rest[0]);
  if (nr > 1) cJSON_AddStringToObject(p, "name_en", rest[1]);
  else if (nr > 0) cJSON_AddStringToObject(p, "name_en", rest[0]);
  if (key) {
    cJSON_AddStringToObject(p, "geo_key", key);
    if (strncmp(key, "geoJSON.status.", 15) == 0)
      cJSON_AddStringToObject(p, "status", key + 15);
    else if (is_point)
      cJSON_AddStringToObject(p, "status", "marker");
    if (is_point) cJSON_AddStringToObject(p, "uid", key);
  } else if (is_point) {
    cJSON_AddStringToObject(p, "status", "marker");
  }
  const char *title = (nr > 1) ? rest[1] : (nr > 0 ? rest[0] : NULL);
  if (title) cJSON_AddStringToObject(p, "title", title);
  for (int i = 0; i < np; i++) free(parts[i]);
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  long long cycle_start = (long long)time(NULL);
  cJSON *doc = feed_get_json(ctx->http, DS_URL, 60000);
  if (!doc) {
    fprintf(stderr, "[" DS_ID "] fetch/parse failed\n");
    return -1;
  }
  cJSON *map = cJSON_GetObjectItem(doc, "map");
  cJSON *feats = cJSON_IsObject(map) ? cJSON_GetObjectItem(map, "features") : NULL;
  if (!cJSON_IsArray(feats)) {
    fprintf(stderr, "[" DS_ID "] no map.features in payload\n");
    cJSON_Delete(doc);
    return -1;                         /* a 200 that is not the map is a failure */
  }
  cJSON *sid = cJSON_GetObjectItem(doc, "id");
  const char *label = jo_sv(doc, "datetime");
  char snap_iso[40] = {0};
  if (cJSON_IsNumber(sid))
    jo_iso_fmt((time_t)sid->valuedouble, 0, snap_iso, sizeof snap_iso);

  int total = cJSON_GetArraySize(feats);
  cJSON *f;
  cJSON_ArrayForEach(f, feats) {
    cJSON *g = cJSON_GetObjectItem(f, "geometry");
    if (g && cJSON_IsNull(g)) cJSON_DeleteItemFromObject(f, "geometry");
    cJSON *p = cJSON_GetObjectItem(f, "properties");
    if (!cJSON_IsObject(p)) {
      p = cJSON_CreateObject();
      cJSON_AddItemToObject(f, "properties", p);
    }
    const char *gt = cJSON_IsObject(g) ? jo_sv(g, "type") : NULL;
    ds_name_fields(p, gt && strcmp(gt, "Point") == 0);
    if (cJSON_IsNumber(sid)) cJSON_AddNumberToObject(p, "snapshot_id", sid->valuedouble);
    if (label) cJSON_AddStringToObject(p, "snapshot_label", label);
    if (snap_iso[0]) {
      cJSON_AddStringToObject(p, "snapshot_at", snap_iso);
      cJSON_AddStringToObject(p, "published_at", snap_iso);
    }
    cJSON_AddStringToObject(p, "record_type", "frontline-feature");
    cJSON_AddStringToObject(p, "link", "https://deepstatemap.live/");
    cJSON_AddStringToObject(p, "attribution", "DeepStateMap.Live");
    /* the map's own drawn area or marker position, not a survey fix */
    cJSON_AddStringToObject(p, "geo_precision", "publisher-drawn");
    cJSON_AddStringToObject(p, "source", "deepstatemap");
  }
  /* Retire the editions older than the LAST complete run, before emitting
   * this one. Why not "older than this run": the scheduler batches writes and
   * flushes them only after run() returns (core/scheduler.c,
   * intel_sink_flush), so this run's rows still carry the previous
   * last_seen_at here, and superseding on this run's start deleted rows that
   * the flush then re-inserted (measured: 125 areas churned on a re-run of an
   * unchanged snapshot). Every row of the previous complete run IS flushed by
   * now, so its start is a safe cut: what goes is exactly what that run did
   * not see. Cost: a replaced area lingers one interval (1 h). */
  long long prev = 0;
  if (ctx->resume_in && sscanf(ctx->resume_in, "s=%lld", &prev) == 1 && prev > 0 &&
      ctx->supersede) {
    long long del = ctx->supersede(ctx, prev);
    if (del > 0) fprintf(stderr, "[" DS_ID "] superseded %lld rows of older snapshots\n", del);
  }
  int n = geojson_emit_features(sink, DS_ID, feats);
  cJSON_Delete(doc);
  fprintf(stderr, "[" DS_ID "] emitted %d of %d features\n", n, total);
  if (n < 0) return -1;
  /* Only a run that read the whole edition becomes the next cut. */
  if (ctx->resume_out) {
    if (n > 0 && n == total) {
      char tok[40];
      snprintf(tok, sizeof tok, "s=%lld", cycle_start);
      ctx->resume_out(ctx, tok);
    } else if (prev > 0) {
      char tok[40];
      snprintf(tok, sizeof tok, "s=%lld", prev);   /* keep the last good cut */
      ctx->resume_out(ctx, tok);
    }
  }
  return 0;
}

static const source_def hz_deepstate_frontlines_def = {
  .id = DS_ID, .collector = "environment",
  .name = "DeepStateMap Ukraine frontlines",
  .name_ja = "DeepStateMap ウクライナ前線",
  .update_interval_sec = 3600, .run = run,
  .category = "defense", .type = "api", .url = DS_URL,
  .description = "Latest DeepStateMap.Live snapshot of the war in Ukraine: occupied, liberated "
                 "and unknown-status areas as polygons, plus the map's markers (airfields, air "
                 "bases, attack directions) with their bilingual names and notes. Each run "
                 "replaces the previous snapshot.",
  .license = "DeepStateMap.Live public map — attribution \"DeepStateMap.Live\".",
  .free_tier = 1,
};
REGISTER_SOURCE(hz_deepstate_frontlines_def)
