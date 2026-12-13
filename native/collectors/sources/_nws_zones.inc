/* collectors/sources/_nws_zones.inc — real polygons for zone-referenced NWS
 * alerts (2026-12-11). Included by intel_gov_disaster.c only.
 *
 * WHY. api.weather.gov serves most active alerts with "geometry": null and
 * the area as a list of zone URLs (properties.affectedZones). Measured
 * 2026-12-12: 611 of 624 active alerts had no geometry, naming 883 distinct
 * zones (881 forecast zones, 2 county zones); severity=Severe, 93 of 104.
 * Such an alert reached the map as nothing at all. Each zone URL answers a
 * GeoJSON Feature whose geometry is the zone's own (Multi)Polygon (measured:
 * /zones/forecast/AKZ317 a MultiPolygon, 66 KB, 0.13 s).
 *
 * WHAT. For an alert with no geometry, every affected zone's geometry is
 * fetched and the polygons are combined into ONE MultiPolygon, the area the
 * alert names. properties.geometry_basis = "nws-zone", geometry_zones lists
 * the zones the shape was built from and geometry_zones_missing those that
 * could not be read (a partial shape says so). Nothing is drawn for an alert
 * none of whose zones could be read. An alert that carries its own polygon
 * is left exactly as published.
 *
 * CACHE. Zone boundaries change rarely: the zone endpoint answers
 * Cache-Control "public, max-age=1791993, s-maxage=604800" (measured), so a
 * zone's geometry is kept in the table nws_zone_cache for 7 days (the CDN's
 * own shared lifetime) and re-fetched after. Created here on first use; when
 * the run has no database handle the cache is this run's memory only. A zone
 * that failed is not cached (asked again next run). */
#include "core/db.h"
#include "third_party/sqlite3.h"

#define NWS_ZONE_TTL_SEC (7L * 86400L)

typedef struct { char *zone; cJSON *geom; } nz_ent;   /* geom NULL = failed */
typedef struct {
  nz_ent *v; int n, cap;
  sqlite3 *h;
  int from_db, fetched, failed;
} nz_cache;

static void nz_init(nz_cache *c, const source_ctx *ctx) {
  memset(c, 0, sizeof *c);
  c->h = (ctx && ctx->db && ctx->db->h) ? ctx->db->h : NULL;
  if (c->h && sqlite3_exec(c->h,
        "CREATE TABLE IF NOT EXISTS nws_zone_cache("
        " zone TEXT PRIMARY KEY, geometry TEXT NOT NULL, name TEXT,"
        " fetched_at INTEGER NOT NULL)", NULL, NULL, NULL) != SQLITE_OK)
    c->h = NULL;
}

static void nz_free(nz_cache *c) {
  for (int i = 0; i < c->n; i++) { free(c->v[i].zone); cJSON_Delete(c->v[i].geom); }
  free(c->v);
  memset(c, 0, sizeof *c);
}

static cJSON *nz_db_get(nz_cache *c, const char *zone) {
  if (!c->h) return NULL;
  sqlite3_stmt *s = NULL;
  cJSON *g = NULL;
  if (sqlite3_prepare_v2(c->h, "SELECT geometry FROM nws_zone_cache WHERE zone=?1 "
                               "AND fetched_at >= ?2", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, zone, -1, SQLITE_STATIC);
    sqlite3_bind_int64(s, 2, (sqlite3_int64)time(NULL) - NWS_ZONE_TTL_SEC);
    if (sqlite3_step(s) == SQLITE_ROW) {
      const char *t = (const char *)sqlite3_column_text(s, 0);
      if (t) g = cJSON_Parse(t);
    }
  }
  sqlite3_finalize(s);
  return g;
}

static void nz_db_put(nz_cache *c, const char *zone, const cJSON *geom, const char *name) {
  if (!c->h || !geom) return;
  char *t = cJSON_PrintUnformatted(geom);
  if (!t) return;
  sqlite3_stmt *s = NULL;
  if (sqlite3_prepare_v2(c->h, "INSERT INTO nws_zone_cache(zone,geometry,name,fetched_at) "
                               "VALUES(?1,?2,?3,?4) ON CONFLICT(zone) DO UPDATE SET "
                               "geometry=excluded.geometry, name=excluded.name, "
                               "fetched_at=excluded.fetched_at", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, zone, -1, SQLITE_STATIC);
    sqlite3_bind_text(s, 2, t, -1, SQLITE_STATIC);
    if (name) sqlite3_bind_text(s, 3, name, -1, SQLITE_STATIC);
    else sqlite3_bind_null(s, 3);
    sqlite3_bind_int64(s, 4, (sqlite3_int64)time(NULL));
    (void)sqlite3_step(s);              /* best effort: a miss is re-fetched */
  }
  sqlite3_finalize(s);
  free(t);
}

/* The zone's geometry (owned by the cache), or NULL when it could not be
 * read. Only https://api.weather.gov/zones/ URLs are fetched. */
static const cJSON *nz_get(nz_cache *c, const source_ctx *ctx, const char *zone) {
  for (int i = 0; i < c->n; i++)
    if (!strcmp(c->v[i].zone, zone)) return c->v[i].geom;
  if (c->n == c->cap) {
    int nc = c->cap ? c->cap * 2 : 256;
    nz_ent *nv = realloc(c->v, (size_t)nc * sizeof *nv);
    if (!nv) return NULL;
    c->v = nv; c->cap = nc;
  }
  cJSON *g = NULL;
  if (strncmp(zone, "https://api.weather.gov/zones/", 30) == 0) {
    g = nz_db_get(c, zone);
    if (g) c->from_db++;
    else if (!(ctx->cancel && *ctx->cancel)) {
      const char *hdrs[] = { "Accept: application/geo+json", NULL };
      cJSON *doc = feed_get_json_h(ctx->http, zone, hdrs, 20000);
      cJSON *dg = doc ? cJSON_GetObjectItem(doc, "geometry") : NULL;
      const char *gt = cJSON_IsObject(dg) ? jo_sv(dg, "type") : NULL;
      if (gt && (!strcmp(gt, "Polygon") || !strcmp(gt, "MultiPolygon"))) {
        g = cJSON_Duplicate(dg, 1);
        cJSON *zp = cJSON_GetObjectItem(doc, "properties");
        nz_db_put(c, zone, g, zp ? jo_sv(zp, "name") : NULL);
        c->fetched++;
      }
      cJSON_Delete(doc);
    }
  }
  if (!g) c->failed++;
  c->v[c->n].zone = strdup(zone);
  c->v[c->n].geom = g;
  if (!c->v[c->n].zone) { cJSON_Delete(g); return NULL; }
  c->n++;
  return g;
}

/* Every polygon of `g` appended to the MultiPolygon coordinate array `mp`. */
static void nz_add_polys(cJSON *mp, const cJSON *g) {
  const char *t = jo_sv(g, "type");
  cJSON *co = cJSON_GetObjectItem(g, "coordinates");
  if (!t || !cJSON_IsArray(co)) return;
  if (!strcmp(t, "Polygon")) {
    cJSON_AddItemToArray(mp, cJSON_Duplicate(co, 1));
  } else if (!strcmp(t, "MultiPolygon")) {
    cJSON *p;
    cJSON_ArrayForEach(p, co) cJSON_AddItemToArray(mp, cJSON_Duplicate(p, 1));
  }
}

/* Give every geometry-less feature of `feats` the union of its zones.
 * Returns the number of features that received a shape. */
static int nws_fill_zone_geometry(const source_ctx *ctx, cJSON *feats, const char *tag) {
  nz_cache c;
  nz_init(&c, ctx);
  int filled = 0, zone_only = 0, unfilled = 0;
  cJSON *f;
  cJSON_ArrayForEach(f, feats) {
    cJSON *g = cJSON_GetObjectItem(f, "geometry");
    if (cJSON_IsObject(g)) continue;              /* its own polygon: untouched */
    cJSON *p = cJSON_GetObjectItem(f, "properties");
    cJSON *zones = p ? cJSON_GetObjectItem(p, "affectedZones") : NULL;
    if (!cJSON_IsArray(zones) || cJSON_GetArraySize(zones) == 0) continue;
    zone_only++;
    cJSON *coords = cJSON_CreateArray();
    cJSON *used = cJSON_CreateArray(), *missing = cJSON_CreateArray();
    cJSON *z;
    cJSON_ArrayForEach(z, zones) {
      if (!cJSON_IsString(z)) continue;
      const cJSON *zg = nz_get(&c, ctx, z->valuestring);
      if (zg) { nz_add_polys(coords, zg); cJSON_AddItemToArray(used, cJSON_CreateString(z->valuestring)); }
      else cJSON_AddItemToArray(missing, cJSON_CreateString(z->valuestring));
    }
    if (cJSON_GetArraySize(coords) > 0) {
      cJSON *mp = cJSON_CreateObject();
      cJSON_AddStringToObject(mp, "type", "MultiPolygon");
      cJSON_AddItemToObject(mp, "coordinates", coords);
      if (g) cJSON_DeleteItemFromObject(f, "geometry");
      cJSON_AddItemToObject(f, "geometry", mp);
      cJSON_AddStringToObject(p, "geometry_basis", "nws-zone");
      cJSON_AddItemToObject(p, "geometry_zones", used);
      if (cJSON_GetArraySize(missing) > 0) cJSON_AddItemToObject(p, "geometry_zones_missing", missing);
      else cJSON_Delete(missing);
      filled++;
    } else {
      cJSON_Delete(coords); cJSON_Delete(used);
      cJSON_AddItemToObject(p, "geometry_zones_missing", missing);
      unfilled++;
    }
  }
  fprintf(stderr, "[%s] zone geometry: %d of %d zone-only alert(s) given their zones' "
                  "polygons (%d unreadable); zones %d cached, %d fetched, %d failed\n",
          tag, filled, zone_only, unfilled, c.from_db, c.fetched, c.failed);
  nz_free(&c);
  return filled;
}
