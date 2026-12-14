/* core/sweepapi.c — see header. */
#include "lib/joenv.h"
#include "sweepapi.h"
#include "../lib/jocore.h"
#include "collcache.h"
#include "camera_store.h"
#include "station_footprints.h"
#include "station_clusterer.h"
#include "linegeom.h"
#include "../third_party/sqlite3.h"
#include "../third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include "../lib/jocore.h"   /* jo_iso_now */


static int is_unified_mode(const char *id) {
  static const char *M[] = {
    "unified-trains","unified-subways","unified-buses","unified-airports",
    "unified-ais-ships","unified-port-infra","unified-flights",
    "unified-highway", NULL };
  for (int i = 0; M[i]; i++) if (!strcmp(id, M[i])) return 1;
  return 0;
}

/* Build a lines+stations FeatureCollection from intel_items for one
 * unified-<mode> source_id (transportRead.readMode shape; raw fragments —
 * stitch/smooth is the documented read-time follow-up). */
static char *unified_fc(db_handle *db, const char *id) {
  cJSON *fc = cJSON_CreateObject();
  cJSON_AddStringToObject(fc, "type", "FeatureCollection");
  cJSON *feats = cJSON_AddArrayToObject(fc, "features");
  int nline = 0, nst = 0;
  cJSON *lines = cJSON_CreateArray();   /* collect raw, then stitch+smooth */
  sqlite3_stmt *st = NULL;

  if (sqlite3_prepare_v2(db->h,
        "SELECT geometry,properties FROM intel_items "
        "WHERE source_id=?1 AND geometry IS NOT NULL "
        "AND json_extract(geometry,'$.type')='LineString'", -1, &st, NULL)
      == SQLITE_OK) {
    sqlite3_bind_text(st, 1, id, -1, SQLITE_TRANSIENT);
    while (sqlite3_step(st) == SQLITE_ROW) {
      const char *gj = (const char *)sqlite3_column_text(st, 0);
      const char *pj = (const char *)sqlite3_column_text(st, 1);
      cJSON *geom = gj ? cJSON_Parse(gj) : NULL;
      if (!geom) continue;
      cJSON *f = cJSON_CreateObject();
      cJSON_AddStringToObject(f, "type", "Feature");
      cJSON_AddItemToObject(f, "geometry", geom);
      cJSON *p = pj ? cJSON_Parse(pj) : NULL;
      cJSON_AddItemToObject(f, "properties", p ? p : cJSON_CreateObject());
      cJSON_AddItemToArray(lines, f);
    }
  }
  sqlite3_finalize(st); st = NULL;

  /* read-time stitch + Chaikin×4 + RDP (== transportStore.getLinesByMode);
   * bus passes through. Lines precede stations in the FC (JS order). */
  {
    const char *mode = strcmp(id, "unified-buses") == 0 ? "bus" : "rail";
    cJSON *sm = linegeom_stitch_smooth(lines, mode);
    cJSON *lf;
    cJSON_ArrayForEach(lf, sm) {
      cJSON_AddItemToArray(feats, cJSON_Duplicate(lf, 1));
      nline++;
    }
    cJSON_Delete(sm);
  }
  cJSON_Delete(lines);

  if (sqlite3_prepare_v2(db->h,
        "SELECT lat,lon,properties FROM intel_items "
        "WHERE source_id=?1 AND lat IS NOT NULL "
        "AND (geometry IS NULL OR json_extract(geometry,'$.type')='Point')",
        -1, &st, NULL) == SQLITE_OK) {
    sqlite3_bind_text(st, 1, id, -1, SQLITE_TRANSIENT);
    while (sqlite3_step(st) == SQLITE_ROW) {
      double lat = sqlite3_column_double(st, 0);
      double lon = sqlite3_column_double(st, 1);
      const char *pj = (const char *)sqlite3_column_text(st, 2);
      cJSON *f = cJSON_CreateObject();
      cJSON_AddStringToObject(f, "type", "Feature");
      cJSON *g = cJSON_CreateObject();
      cJSON_AddStringToObject(g, "type", "Point");
      cJSON *gc = cJSON_CreateArray();
      cJSON_AddItemToArray(gc, cJSON_CreateNumber(lon));
      cJSON_AddItemToArray(gc, cJSON_CreateNumber(lat));
      cJSON_AddItemToObject(g, "coordinates", gc);
      cJSON_AddItemToObject(f, "geometry", g);
      cJSON *p = pj ? cJSON_Parse(pj) : NULL;
      cJSON_AddItemToObject(f, "properties", p ? p : cJSON_CreateObject());
      cJSON_AddItemToArray(feats, f);
      nst++;
    }
  }
  sqlite3_finalize(st);

  cJSON *meta = cJSON_AddObjectToObject(fc, "_meta");
  char src[64]; snprintf(src, sizeof src, "transport_store:%s",
                         id + strlen("unified-"));
  cJSON_AddStringToObject(meta, "source", src);
  char now[32]; jo_iso_now(now, sizeof now);
  cJSON_AddStringToObject(meta, "fetchedAt", now);
  cJSON_AddNumberToObject(meta, "recordCount", nline + nst);
  cJSON_AddBoolToObject(meta, "live", (nline + nst) > 0);
  cJSON_AddNumberToObject(meta, "db_stations", nst);
  cJSON_AddNumberToObject(meta, "db_lines", nline);
  char *out = cJSON_PrintUnformatted(fc);
  cJSON_Delete(fc);
  return out;
}

/* 1 if `id` is one of the sweep layers handled here. */
static int sweepapi_is_sweep(const char *id) {
  if (!id || !*id) return 0;
  return !strcmp(id, "cameras")
      || !strcmp(id, "unified-station-footprints")
      || !strcmp(id, "unified-stations")
      || is_unified_mode(id);
}

/* WRITE-TIME: the full heavy build (unchanged logic, just no longer on the
 * request path). Called by the scheduler after a map_cron source runs. */
char *sweepapi_build(db_handle *db, const char *id) {
  if (!sweepapi_is_sweep(id)) return NULL;
  if (!strcmp(id, "cameras"))                   return camera_fc_json(db);
  if (!strcmp(id, "unified-station-footprints"))return station_footprints_fc_json(db);
  if (!strcmp(id, "unified-stations"))          return station_clusterer_linedots_fc_json(db);
  return unified_fc(db, id);
}

/* BOUNDED raw-points FC straight from intel_items — "the points already in
 * the DB, instantly" (owner's spec). No stitch, no smooth, no full scan,
 * never on the heavy path. Cap is env-tunable (JO_SWEEP_LIMIT). The full
 * nationwide stitched FC is intentionally NOT served (it is ~300MB for
 * unified-trains and unusable for a single map response). */
static int sweep_limit(void) {
  return jo_env_int_strict("JO_SWEEP_LIMIT", 10000, 1, INT_MAX);
}
/* A stable order (rowid, i.e. storage order) and an offset, so a capped
 * layer can be read whole page by page: without ORDER BY the LIMIT window was
 * whatever the plan visited first and the next request could not continue
 * it. `meta.next_offset` is the offset of the next page, null at the end. */
static char *cold_points_fc(db_handle *db, const char *id, long long offset) {
  int LIM = sweep_limit();
  if (offset < 0) offset = 0;
  cJSON *fc = cJSON_CreateObject();
  cJSON_AddStringToObject(fc, "type", "FeatureCollection");
  cJSON *feats = cJSON_AddArrayToObject(fc, "features");
  sqlite3_stmt *st = NULL;
  int n = 0, capped = 0, read_ok = 0, step_rc = SQLITE_ERROR;
  if (sqlite3_prepare_v2(db->h,
        "SELECT lat,lon,geometry,properties FROM intel_items "
        "WHERE source_id=?1 AND lat IS NOT NULL ORDER BY rowid LIMIT ?2 OFFSET ?3",
        -1, &st, NULL) == SQLITE_OK) {
    sqlite3_bind_text(st, 1, id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 2, (sqlite3_int64) LIM + 1);   /* one past: is there more? */
    sqlite3_bind_int64(st, 3, (sqlite3_int64) offset);
    while ((step_rc = sqlite3_step(st)) == SQLITE_ROW) {
      if (n >= LIM) { capped = 1; break; }   /* `capped` is true only when a row was left out */
      const char *gj = (const char *)sqlite3_column_text(st, 2);
      const char *pj = (const char *)sqlite3_column_text(st, 3);
      cJSON *f = cJSON_CreateObject();
      cJSON_AddStringToObject(f, "type", "Feature");
      cJSON *geom = gj ? cJSON_Parse(gj) : NULL;
      if (!geom) {
        geom = cJSON_CreateObject();
        cJSON_AddStringToObject(geom, "type", "Point");
        cJSON *gc = cJSON_CreateArray();
        cJSON_AddItemToArray(gc, cJSON_CreateNumber(sqlite3_column_double(st,1)));
        cJSON_AddItemToArray(gc, cJSON_CreateNumber(sqlite3_column_double(st,0)));
        cJSON_AddItemToObject(geom, "coordinates", gc);
      }
      cJSON_AddItemToObject(f, "geometry", geom);
      cJSON *p = pj ? cJSON_Parse(pj) : NULL;
      cJSON_AddItemToObject(f, "properties", p ? p : cJSON_CreateObject());
      cJSON_AddItemToArray(feats, f);
      n++;
    }
    read_ok = capped || step_rc == SQLITE_DONE;
  }
  sqlite3_finalize(st);
  cJSON *meta = cJSON_AddObjectToObject(fc, "_meta");
  cJSON_AddStringToObject(meta, "source", id);
  cJSON_AddNumberToObject(meta, "offset", (double)offset);
  cJSON_AddStringToObject(meta, "order", "rowid");
  if (capped) cJSON_AddNumberToObject(meta, "next_offset", (double)(offset + n));
  else        cJSON_AddNullToObject(meta, "next_offset");
  if (!read_ok) {
    cJSON_AddBoolToObject(meta, "complete", 0);
    cJSON_AddStringToObject(meta, "error", "intel_items read failed; the "
                            "features listed are not the whole page");
  }
  char now[32]; jo_iso_now(now, sizeof now);
  cJSON_AddStringToObject(meta, "fetchedAt", now);
  cJSON_AddNumberToObject(meta, "recordCount", n);
  cJSON_AddBoolToObject(meta, "live", 0);
  cJSON_AddStringToObject(meta, "cache_status", "cold");
  cJSON_AddBoolToObject(meta, "capped", capped);
  /* Rule 2: a bounded view states how much exists, in band. And the old note
   * promised "until the scheduled prebuild runs" — no prebuild is scheduled
   * (sweepapi_build has no caller, deliberately: the stitched nationwide FC is
   * ~300 MB for unified-trains), so the promise was false (audit 2026-11-07). */
  long long avail = -1;
  if (capped) {
    sqlite3_stmt *cs = NULL;
    if (sqlite3_prepare_v2(db->h, "SELECT COUNT(*) FROM intel_items "
                           "WHERE source_id=?1 AND lat IS NOT NULL", -1, &cs,
                           NULL) == SQLITE_OK) {
      sqlite3_bind_text(cs, 1, id, -1, SQLITE_TRANSIENT);
      if (sqlite3_step(cs) == SQLITE_ROW) avail = sqlite3_column_int64(cs, 0);
    }
    sqlite3_finalize(cs);
  } else {
    avail = n;
  }
  if (avail >= 0) cJSON_AddNumberToObject(meta, "records_available", (double)avail);
  else            cJSON_AddNullToObject(meta, "records_available");
  cJSON_AddStringToObject(meta, "description",
    "Raw stored points, bounded by JO_SWEEP_LIMIT (records_available says how "
    "many exist). The stitched, smoothed line build is not served for these "
    "layers: nationwide it is ~300 MB, too large for one map response.");
  char *out = cJSON_PrintUnformatted(fc);
  cJSON_Delete(fc);
  return out;
}

/* INSTANT read path: prebuilt FC from collector_cache, else the layer's own
 * store, else a bounded cold FC from intel_items.
 *
 * This used to be an unconditional `return cold_points_fc(db, id)`, i.e. the
 * collector_cache branch the header promises did not exist and the three
 * store-backed layers were served by a query that cannot find their rows:
 * cold_points_fc filters `intel_items WHERE source_id = <layer id>`, but
 * "cameras", "unified-stations" and "unified-station-footprints" are LAYER ids
 * whose records live in camera_store / the clusterer / the footprints table
 * under different source ids. /api/data/cameras therefore always returned an
 * empty FeatureCollection.
 *
 * Those three builders read purpose-built, already-bounded tables (not a
 * nationwide intel_items scan), so serving them here is safe; the unified-*
 * modes keep the bounded cold path, which is what their comment describes. */
char *sweepapi_data(db_handle *db, const char *id) {
  return sweepapi_data_at(db, id, 0);
}

char *sweepapi_data_at(db_handle *db, const char *id, long long offset) {
  if (!sweepapi_is_sweep(id)) return NULL;

  long long age = 0;
  if (offset <= 0) {
    char *cached = collcache_get(db, id, &age);
    if (cached) return cached;
  }

  if (!strcmp(id, "cameras"))                    return camera_fc_json(db);
  if (!strcmp(id, "unified-station-footprints")) return station_footprints_fc_json(db);
  if (!strcmp(id, "unified-stations"))           return station_clusterer_linedots_fc_json(db);

  return cold_points_fc(db, id, offset);
}
