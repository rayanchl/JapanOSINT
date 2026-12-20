/* core/dataapi.c — see dataapi.h.
 *
 * Faithful port of server/src/routes/data.js → respondWithData() general
 * path, under the unified C source ABI. data.js is ~1843 lines but most of it
 * is (a) ~50 thin per-id router.get() wrappers that all call respondWithData
 * with {sourceId, layerType, collectorKey} (collapsed here: under the unified
 * ABI collectorKey == sourceId == the registry id) and (b) a handful of
 * per-collector special-case routes. The reusable core is respondWithData.
 *
 * REPRODUCED faithfully:
 *  - registry_get(id) lookup → run() through an in-memory capture intel_sink,
 *    reconstructing each emitted item's Feature from geometry_geojson +
 *    properties_json (identical to lib/unified.c's cap_emit).
 *  - The canonical envelope { type:'FeatureCollection', features, _meta:{...} }
 *    with the exact normaliseFc()/buildFcFromIntel() _meta keys: source,
 *    fetchedAt, recordCount, live, description (+ cache_status, age_ms,
 *    ttl_ms, served_from).
 *  - The empty-FC-when-no-collector graceful path: an unknown collector that
 *    still has intel_items rows serves those (buildFcFromIntel fallback); a
 *    truly registered-but-empty source returns the explicit empty FC with
 *    description "No collector registered for this source." — NEVER a 404.
 *  - The intel-envelope branch: a collector that emits only non-geo items
 *    (data.kind === 'intel') yields the migrated-to-intel empty FC with
 *    migrated_to_intel / intel_endpoint meta.
 *  - The collector_cache + collector_ttls TTL semantics: SQLite-backed,
 *    fetched_at + ttl_ms expiry, ON CONFLICT upsert, TTL clamp
 *    [MIN,MAX] with DEFAULT_TTL fallback — a direct port of
 *    utils/collectorCache.js. Cache HIT short-circuits the run and serves the
 *    intel_items reconstruction (cache_status:'hit'), exactly as data.js does.
 *  - selectGeoFeatures() row→Feature shaping (the buildFcFromIntel source):
 *    the SELECT column set, the default `lat IS NOT NULL` filter, parsed
 *    properties spread + the fixed overlay keys in JS order, geometry from
 *    the geometry column else a Point fallback from lat/lon.
 *
 * DOCUMENTED DEVIATIONS (subsystem absent in C scope / out of this port):
 *  - layer_work_* telemetry (broadcastLayerWorkStarted/Finished →
 *    utils/layerEvents.js → the WS broadcaster) is a NO-OP stub here: it
 *    needs the websocket broadcaster subsystem, which is not in scope for
 *    this file. See lw_started()/lw_finished() below — call sites are kept so
 *    wiring it later is mechanical.
 *  - The ?at=<iso>&window=<sec> time-slider replay short-circuit
 *    (getTemporalForLayer + emptyReplayFc + the windowed selectGeoFeatures
 *    branch) is not ported: the C HTTP layer does not thread query params to
 *    this entrypoint (signature is (db,id) only). The live path is the
 *    general path; replay is the documented follow-up.
 *  - mirrorCollectorOutput (utils/collectorMirror.js): in the unified C ABI
 *    every source already emits straight into the real intel_sink on its
 *    scheduled/explicit runs (core/intel.c), so intel_items IS the master.
 *    Here we run the collector through a capture sink to BUILD the response
 *    (matching normaliseFc's collector output), and additionally serve the
 *    intel_items reconstruction when rows already exist — same observable
 *    result as data.js's "prefer intel_items, fall back to collector FC".
 *    We deliberately do not double-write intel_items from this read path.
 *  - withCollectorRun / annotateLastHit (utils/collectorTap.js — last-hit
 *    bookkeeping for the SourcesPanel) is not ported: separate subsystem.
 *  - Per-collector special-case routes in data.js (camera snapshot capture &
 *    allowlist, /cameras/discovery-feed, MLIT dam-live, flights ADSB
 *    snapshot poller, OpenSky OAuth, flight-enrich cache) are NOT general
 *    respondWithData paths — they are bespoke handlers and out of scope for
 *    this generic endpoint. The general collector path is ported.
 */
#include "dataapi.h"
#include "../lib/jocore.h"
#include "collcache.h"
#include "layertab.h"           /* curated taxonomy + source→layer resolver */
#include "intel_attr.h"         /* a workspace's search-derived shared rows */
#include "entity_fusion.h"       /* serve-time entity fusion */
#include "../lib/joenv.h"
#include <pthread.h>
#include "../source.h"
#include "../third_party/sqlite3.h"
#include "../third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include "../lib/jocore.h"   /* jo_iso_now */

/* ── collectorCache.js constants (verbatim) ─────────────────────────────── */
#define DEFAULT_TTL_MS (15LL * 60 * 1000)        /* 15 min */

/* The collector_cache get/set/clampTtl port lives in core/collcache.c
 * (collcache_get / collcache_set) and is shared with sweepapi.c and
 * scheduler.c. This file used to carry a byte-identical private copy — same
 * SQL, same [1min,24h] clamp with the same 15-min default, same
 * `age <= ttl_ms` freshness test — which has been removed in favour of the
 * shared one. Behaviour is unchanged. */

/* ISO-8601 UTC with milliseconds: jo_iso_now_ms() (lib/jocore.h). */

/* getTtlMs(key): collector_ttls row else DEFAULT_TTL_MS. The table is
 * created/seeded by the Node side (collectorCache.js / database.js); we read
 * it if present and tolerate its absence (fresh C-only DB → default). */
static long long get_ttl_ms(db_handle *db, const char *key) {
  sqlite3_stmt *s = NULL;
  long long ttl = DEFAULT_TTL_MS;
  if (sqlite3_prepare_v2(db->h,
        "SELECT ttl_ms FROM collector_ttls WHERE key=?1", -1, &s, NULL)
      == SQLITE_OK) {
    sqlite3_bind_text(s, 1, key, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW &&
        sqlite3_column_type(s, 0) != SQLITE_NULL)
      ttl = sqlite3_column_int64(s, 0);
  }
  sqlite3_finalize(s);
  return ttl;
}

/* layer_work_* telemetry — DOCUMENTED NO-OP (see header). Call sites are
 * retained at the same points data.js broadcasts so wiring the WS
 * broadcaster later is a one-liner per call. */
static void lw_started(const char *id) { (void)id; }
static void lw_finished(const char *id, int record_count,
                        const char *cache_status) {
  (void)id; (void)record_count; (void)cache_status;
}

/* ── capture sink (verbatim port of lib/unified.c cap_emit) ─────────────── */
typedef struct { cJSON *arr; } cap_ctx;

static int cap_emit(struct intel_sink *s, const intel_item *it) {
  cap_ctx *c = (cap_ctx *)s->ctx;
  cJSON *g = (it->geometry_geojson && *it->geometry_geojson)
               ? cJSON_Parse(it->geometry_geojson) : NULL;
  cJSON *p = (it->properties_json && *it->properties_json)
               ? cJSON_Parse(it->properties_json) : NULL;
  if (!g || !p) { cJSON_Delete(g); cJSON_Delete(p); return 0; }
  cJSON *f = cJSON_CreateObject();
  cJSON_AddStringToObject(f, "type", "Feature");
  cJSON_AddItemToObject(f, "geometry", g);
  cJSON_AddItemToObject(f, "properties", p);
  cJSON_AddItemToArray(c->arr, f);
  return 1;
}

/* ── selectGeoFeatures() helpers (port of camera_store.c row shaping) ───── */

/* Move every member of `src` into `dst` (shallow, by reference). Equivalent
 * to the `...properties` object spread; `src` is emptied so the caller's
 * cJSON_Delete(src) is a no-op container free. */
static void spread_into(cJSON *dst, cJSON *src) {
  if (!cJSON_IsObject(src)) return;
  cJSON *child = src->child;
  src->child = NULL;
  while (child) {
    cJSON *next = child->next;
    child->next = child->prev = NULL;
    cJSON_AddItemToObject(dst, child->string, child);
    child = next;
  }
}

/* Overlay key = string|null, replacing any spread-in value (JS literal order:
 * later key wins). */
static void set_str_or_null(cJSON *o, const char *k, const char *v) {
  cJSON_DeleteItemFromObject(o, k);
  if (v) cJSON_AddStringToObject(o, k, v);
  else   cJSON_AddNullToObject(o, k);
}
static void set_item(cJSON *o, const char *k, cJSON *v) {
  cJSON_DeleteItemFromObject(o, k);
  cJSON_AddItemToObject(o, k, v);
}

/* selectGeoFeatures row → Feature. Column order MUST match the SELECT in
 * intel_fc_features() below. Identical shaping to camera_store.c
 * row_to_feature (which is itself the selectGeoFeatures port). */
static cJSON *row_to_feature(sqlite3_stmt *s) {
  /* 0 uid,1 source_id,2 sub_source_id,3 record_type,4 lat,5 lon,6 geometry,
   * 7 title,8 summary,9 link,10 language,11 published_at,12 fetched_at,
   * 13 properties,14 tags */
  const char *c_uid = (const char *)sqlite3_column_text(s, 0);
  const char *c_src = (const char *)sqlite3_column_text(s, 1);
  int subnull = sqlite3_column_type(s, 2) == SQLITE_NULL;
  const char *c_sub = subnull ? NULL : (const char *)sqlite3_column_text(s, 2);
  int rtnull = sqlite3_column_type(s, 3) == SQLITE_NULL;
  const char *c_rt = rtnull ? NULL : (const char *)sqlite3_column_text(s, 3);
  int latnull = sqlite3_column_type(s, 4) == SQLITE_NULL;
  int lonnull = sqlite3_column_type(s, 5) == SQLITE_NULL;
  double lat = sqlite3_column_double(s, 4), lon = sqlite3_column_double(s, 5);
  int gnull = sqlite3_column_type(s, 6) == SQLITE_NULL;
  const char *c_geom = gnull ? NULL : (const char *)sqlite3_column_text(s, 6);
  int tnull = sqlite3_column_type(s, 7) == SQLITE_NULL;
  const char *c_title = tnull ? NULL : (const char *)sqlite3_column_text(s, 7);
  int sumnull = sqlite3_column_type(s, 8) == SQLITE_NULL;
  const char *c_summ = sumnull ? NULL : (const char *)sqlite3_column_text(s, 8);
  int lknull = sqlite3_column_type(s, 9) == SQLITE_NULL;
  const char *c_link = lknull ? NULL : (const char *)sqlite3_column_text(s, 9);
  int lgnull = sqlite3_column_type(s, 10) == SQLITE_NULL;
  const char *c_lang = lgnull ? NULL : (const char *)sqlite3_column_text(s, 10);
  int pbnull = sqlite3_column_type(s, 11) == SQLITE_NULL;
  const char *c_pub = pbnull ? NULL : (const char *)sqlite3_column_text(s, 11);
  int ftnull = sqlite3_column_type(s, 12) == SQLITE_NULL;
  const char *c_fetch = ftnull ? NULL : (const char *)sqlite3_column_text(s, 12);
  int prnull = sqlite3_column_type(s, 13) == SQLITE_NULL;
  const char *c_props = prnull ? NULL : (const char *)sqlite3_column_text(s, 13);
  int tgnull = sqlite3_column_type(s, 14) == SQLITE_NULL;
  const char *c_tags = tgnull ? NULL : (const char *)sqlite3_column_text(s, 14);

  cJSON *props = NULL;
  if (c_props && *c_props) props = cJSON_Parse(c_props);
  if (!props) props = cJSON_CreateObject();
  cJSON *tags = NULL;
  if (c_tags && *c_tags) tags = cJSON_Parse(c_tags);
  if (!tags) tags = cJSON_CreateArray();

  cJSON *geometry = NULL;
  if (c_geom && *c_geom) geometry = cJSON_Parse(c_geom);
  if (!geometry && !latnull && !lonnull) {
    geometry = cJSON_CreateObject();
    cJSON_AddStringToObject(geometry, "type", "Point");
    cJSON *gc = cJSON_CreateArray();
    cJSON_AddItemToArray(gc, cJSON_CreateNumber(lon));
    cJSON_AddItemToArray(gc, cJSON_CreateNumber(lat));
    cJSON_AddItemToObject(geometry, "coordinates", gc);
  }

  cJSON *out = cJSON_CreateObject();
  cJSON_AddStringToObject(out, "type", "Feature");
  cJSON_AddItemToObject(out, "geometry",
                        geometry ? geometry : cJSON_CreateNull());

  cJSON *pr = cJSON_CreateObject();
  spread_into(pr, props);                          /* ...properties */
  set_str_or_null(pr, "uid", c_uid);
  set_str_or_null(pr, "source_id", c_src);
  set_str_or_null(pr, "sub_source_id", c_sub);
  set_str_or_null(pr, "record_type", c_rt);
  set_str_or_null(pr, "title", c_title);
  set_str_or_null(pr, "summary", c_summ);
  set_str_or_null(pr, "link", c_link);
  set_str_or_null(pr, "language", c_lang);
  set_str_or_null(pr, "published_at", c_pub);
  set_str_or_null(pr, "fetched_at", c_fetch);
  set_item(pr, "tags", tags);                      /* tags array (moved in) */
  cJSON_AddItemToObject(out, "properties", pr);

  cJSON_Delete(props);                             /* now an empty shell */
  return out;
}

/* buildFcFromIntel(sourceId): selectGeoFeatures({sourceId}) — features array
 * for source_id=?1 AND lat IS NOT NULL (the includeUngeocoded=false default).
 * Returns the cJSON features array (caller owns it); never NULL (may be
 * empty — caller decides, mirroring `fc.features.length === 0 ⇒ null`). */
/* The tenant a read is scoped to: the caller's own rows plus the shared
 * corpus, through INTEL_ATTR_VISIBLE (core/intel_attr.h), so a shared row
 * another workspace's search produced is not served, counted, nor makes a
 * generated layer exist. intel_items.tenant_id is NOT NULL DEFAULT 'legacy',
 * so the shared corpus is the literal 'legacy'. A NULL/empty tenant binds ""
 * — no row's own tenant and no workspace's attribution — so the predicate is
 * the unattributed shared corpus alone (binding 'legacy' would admit every
 * workspace's search-derived rows through the first disjunct). */
static const char *tenant_or_shared(const char *tenant) {
  return (tenant && *tenant) ? tenant : "";
}

static cJSON *intel_fc_features(db_handle *db, const char *source_id,
                                const char *tenant) {
  static const char *Q =
    "SELECT uid, source_id, sub_source_id, record_type, lat, lon, geometry,"
    "       title, summary, link, language, published_at, fetched_at,"
    "       properties, tags"
    "  FROM intel_items"
    " WHERE source_id = ?1 AND lat IS NOT NULL AND "
    INTEL_ATTR_VISIBLE("intel_items.tenant_id", "intel_items.uid", "?2");
  cJSON *feats = cJSON_CreateArray();
  sqlite3_stmt *s = NULL;
  if (sqlite3_prepare_v2(db->h, Q, -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, source_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, tenant_or_shared(tenant), -1, SQLITE_TRANSIENT);
    while (sqlite3_step(s) == SQLITE_ROW)
      cJSON_AddItemToArray(feats, row_to_feature(s));
  }
  sqlite3_finalize(s);
  return feats;
}

/* ── LAYER FeatureCollections (v2 — /api/layers/:id/geojson, /api/data) ───
 *
 * intel_fc_features() above serves ONE source. A layer (core/layers.def) is a
 * SET of sources fused by data_type+modality, or a generated catch-all over
 * every geocoded row whose source resolves to no layer at all. The predicate
 * is spliced as a trusted, quote-escaped IN (...) fragment built by
 * layertab.c — no user input reaches the SQL text (the layer id is only ever
 * COMPARED against known ids, never spliced).
 *
 * BOUNDED, IN-BAND (house rule 2): one crime layer measured ~300 MB as an
 * unbounded FC, which no client survives — so the FC takes LIMIT/OFFSET over
 * a total order (rowid) and states records_available vs records_used and the
 * offset to resume from in _meta. Every row stays reachable by paging;
 * nothing is silently sliced. */

#define LAYER_FC_DEFAULT_LIMIT 10000
#define LAYER_FC_MAX_LIMIT     50000

/* COUNT(*) over `where` (a complete WHERE-clause tail). -1 if the count could
 * not be taken — rule 1: never report a number we did not obtain. */
static long long count_where(db_handle *db, const char *where) {
  char *q = sqlite3_mprintf("SELECT COUNT(*) FROM intel_items WHERE (%s) AND tenant_id='legacy'", where);
  if (!q) return -1;
  sqlite3_stmt *s = NULL;
  long long n = -1;
  if (sqlite3_prepare_v2(db->h, q, -1, &s, NULL) == SQLITE_OK &&
      sqlite3_step(s) == SQLITE_ROW)
    n = sqlite3_column_int64(s, 0);
  sqlite3_finalize(s);
  sqlite3_free(q);
  return n;
}

/* Features for `where`, ORDER BY rowid (the INTEGER PRIMARY KEY — a total
 * order, so paging across a boundary cannot repeat or drop a row), bounded.
 * Same column set + row shaping as intel_fc_features. */
static cJSON *fc_features_where(db_handle *db, const char *where,
                                int limit, int offset) {
  char *q = sqlite3_mprintf(
    "SELECT uid, source_id, sub_source_id, record_type, lat, lon, geometry,"
    "       title, summary, link, language, published_at, fetched_at,"
    "       properties, tags"
    "  FROM intel_items WHERE (%s) AND tenant_id='legacy' ORDER BY rowid LIMIT %d OFFSET %d",
    where, limit, offset);
  if (!q) return NULL;
  cJSON *feats = cJSON_CreateArray();
  sqlite3_stmt *s = NULL;
  if (sqlite3_prepare_v2(db->h, q, -1, &s, NULL) == SQLITE_OK)
    while (sqlite3_step(s) == SQLITE_ROW)
      cJSON_AddItemToArray(feats, row_to_feature(s));
  sqlite3_finalize(s);
  sqlite3_free(q);
  return feats;
}

/* WHERE-clause tail for a layer id, malloc'd, or NULL when `layer_id` names
 * no layer this server knows (caller → 404). Handles all three kinds:
 *   curated/declared:  source_id IN (<members>)
 *   rt-<slug>:         unassigned sources AND record_type slugs to <slug>
 *   unassigned-geocoded: unassigned sources AND record_type NULL/empty
 * `member_count`/`is_generated` report shape for _meta. */
static char *layer_where_body(db_handle *db, const char *layer_id,
                              const char *tpred,
                              int *member_count, int *is_generated) {
  *member_count = 0;
  *is_generated = 0;

  int nmem = 0;
  char *members = layertab_members_in(layer_id, &nmem);
  if (members) {
    /* The cameras layer is ALSO the camera keyspace: every row camera_upsert()
     * writes (uid "camera-discovery|<camera_uid>", record_type 'camera') is a
     * camera whatever source wrote it — the Fintraffic weathercam presets and
     * the NZTA cameras are upserted by transport collectors whose other rows
     * belong to transport layers. GET /api/data/cameras (camera_fc_json) has
     * always served the keyspace; /api/layers/cameras/geojson served only the
     * member sources, so the site and the app drew different camera sets.
     * Both now read this one predicate (core/camera_store.c CAMERA_UID_LIKE). */
    int cams = strcmp(layer_id, "cameras") == 0;
    char *w = cams
      ? sqlite3_mprintf("lat IS NOT NULL AND (source_id IN (%s) OR "
                        "(record_type = 'camera' AND uid LIKE 'camera-discovery|%%'))",
                        members)
      : sqlite3_mprintf("lat IS NOT NULL AND source_id IN (%s)", members);
    free(members);
    *member_count = nmem;
    if (!w) return NULL;
    char *out = strdup(w);         /* strdup: callers free() uniformly */
    sqlite3_free(w);
    return out;
  }
  /* A curated layer whose match set is empty today still EXISTS — it serves
   * an honest empty FC, not a 404 (the taxonomy is a promise). */
  if (layertab_get(layer_id)) return strdup("lat IS NOT NULL AND 0");

  /* Generated ids. The unassigned population is "every geocoded row whose
   * source id is NOT in the assigned set" — computed as NOT IN over the same
   * escaped fragment, so the partition is the exact complement of the
   * curated/declared side and the totals add up. */
  int is_unassigned = strcmp(layer_id, "unassigned-geocoded") == 0;
  int is_rt = strncmp(layer_id, "rt-", 3) == 0;
  if (!is_unassigned && !is_rt) return NULL;

  int nas = 0;
  char *assigned = layertab_assigned_in(&nas);
  const char *not_in_pre = assigned ? " AND source_id NOT IN (" : "";
  const char *not_in_post = assigned ? ")" : "";

  char *w = NULL;
  if (is_unassigned) {
    w = sqlite3_mprintf(
      "lat IS NOT NULL%s%s%s AND (record_type IS NULL OR record_type='')",
      not_in_pre, assigned ? assigned : "", not_in_post);
  } else {
    /* rt-<slug>: find the actual record_type strings that slug to it among
     * the unassigned geocoded rows (several may collide onto one slug — they
     * are then the same layer, which keeps the partition exact). */
    char *rts = NULL; size_t rtlen = 0, rtcap = 0; int nrt = 0;
    char *dq = sqlite3_mprintf(
      "SELECT DISTINCT record_type FROM intel_items"
      " WHERE %s AND lat IS NOT NULL AND record_type IS NOT NULL"
      " AND record_type<>''%s%s%s",
      tpred, not_in_pre, assigned ? assigned : "", not_in_post);
    if (dq) {
      sqlite3_stmt *s = NULL;
      if (sqlite3_prepare_v2(db->h, dq, -1, &s, NULL) == SQLITE_OK) {
        while (sqlite3_step(s) == SQLITE_ROW) {
          const char *rt = (const char *)sqlite3_column_text(s, 0);
          if (!rt) continue;
          char slug[128]; layertab_rt_slug(rt, slug, sizeof slug);
          if (!slug[0] || strcmp(layer_id + 3, slug) != 0) continue;
          /* grow "'a','b'" — same escaping discipline as layertab */
          size_t need = strlen(rt) * 2 + 4;
          if (rtlen + need + 1 > rtcap) {
            size_t nc = rtcap ? rtcap * 2 : 512;
            while (nc < rtlen + need + 1) nc *= 2;
            char *nb = realloc(rts, nc);
            if (!nb) { free(rts); rts = NULL; break; }
            rts = nb; rtcap = nc;
          }
          char *wp = rts + rtlen;
          if (nrt) *wp++ = ',';
          *wp++ = '\'';
          for (const char *p = rt; *p; p++) {
            if (*p == '\'') *wp++ = '\'';
            *wp++ = *p;
          }
          *wp++ = '\''; *wp = 0;
          rtlen = (size_t)(wp - rts);
          nrt++;
        }
      }
      sqlite3_finalize(s);
      sqlite3_free(dq);
    }
    if (rts && nrt > 0) {
      w = sqlite3_mprintf(
        "lat IS NOT NULL%s%s%s AND record_type IN (%s)",
        not_in_pre, assigned ? assigned : "", not_in_post, rts);
    }
    free(rts);
  }
  free(assigned);
  if (!w) return NULL;
  char *out = strdup(w);
  sqlite3_free(w);
  *is_generated = 1;
  return out;
}

/* layer_where_body() scoped to `tenant` (own rows + the shared corpus). The
 * predicate wraps EVERY arm, including the record_type discovery that names
 * an rt-<slug> layer, so another tenant's rows can neither be served, counted
 * nor make a generated layer exist. The tenant is quoted by %Q, never spliced
 * raw. */
static char *layer_where(db_handle *db, const char *layer_id,
                         const char *tenant,
                         int *member_count, int *is_generated) {
  char *lit = sqlite3_mprintf("%Q", tenant_or_shared(tenant));
  if (!lit) return NULL;
  char vis[1024];
  int vn = intel_attr_visible_sql(vis, sizeof vis, "intel_items.tenant_id",
                                  "intel_items.uid", lit);
  sqlite3_free(lit);
  if (vn < 0) return NULL;
  char *tp = sqlite3_mprintf("%s", vis);
  if (!tp) return NULL;
  char *body = layer_where_body(db, layer_id, tp, member_count, is_generated);
  char *out = NULL;
  if (body) {
    char *w = sqlite3_mprintf("%s AND (%s)", tp, body);
    free(body);
    if (w) { out = strdup(w); sqlite3_free(w); }
  }
  sqlite3_free(tp);
  return out;
}

/* ── ENTITY FUSION (core/entity_fusion.h, core/fusion_keys.def) ────────────
 *
 * A layer whose data_type declares identity keys is served one feature per
 * ENTITY. The grouping needs every row of the layer (two reports of one
 * aircraft can sit 400,000 rowids apart), which a page cannot see, so it is
 * computed once over the whole predicate and CACHED: the cache holds only
 * rowids and group boundaries, never features, and a page then fetches its
 * own groups' rows by rowid. Valid while the predicate's COUNT and MAX(rowid)
 * are unchanged (a new or replaced row invalidates it) and for at most
 * JO_FUSION_TTL_SEC (default 300 s: an upsert in place changes neither, and a
 * proximity match depends on a position). Groups are ordered by their first
 * row, so paging is over a total order exactly like the unfused path, in
 * FEATURE units. Measured cost: docs/entity-fusion-audit-2026-12-09.md. */

#define FUSION_CACHE_SLOTS 24

typedef struct {
  char layer[384];          /* the cache key, fz_key(): layer + tenant            */
  long long count, maxrow;
  time_t built;
  long long build_ms;
  int ngroups, nrows;
  long long *rowids;        /* rows, grouped; group g = [gstart[g], gstart[g+1]) */
  int *gstart;              /* ngroups + 1 entries                               */
  unsigned char *gbasis;
  int fused_groups;         /* groups with > 1 member                            */
  int basis_n[3];           /* groups linked by id / url / proximity+name        */
} fz_entry;

static fz_entry g_fz[FUSION_CACHE_SLOTS];
static pthread_mutex_t g_fz_mu = PTHREAD_MUTEX_INITIALIZER;

static void fz_free(fz_entry *e) {
  free(e->rowids); free(e->gstart); free(e->gbasis);
  memset(e, 0, sizeof *e);
}

static int fusion_enabled(void) { return jo_env_bool("JO_FUSION", 1); }

int dataapi_layer_is_fused(const char *id) {
  return fusion_enabled() && id && fusion_rule_for_layer(id) != NULL;
}

/* The fusion cache key: a grouping is built over the TENANT-scoped predicate
 * (layer_where), so it belongs to (layer, tenant) and is never served or
 * counted for another workspace. 0 when the key does not fit (not cached). */
static int fz_key(const char *layer_id, const char *tenant, char *out, size_t n) {
  int k = snprintf(out, n, "%s\x1f%s", layer_id, tenant_or_shared(tenant));
  return k > 0 && (size_t)k < n;
}

int dataapi_fusion_cached(const char *layer_id, const char *tenant,
                          long long *features,
                          long long *rows, long long *fused_groups,
                          long long *age_s) {
  if (!layer_id || !*layer_id) return 0;
  char key[sizeof ((fz_entry *)0)->layer];
  if (!fz_key(layer_id, tenant, key, sizeof key)) return 0;
  layer_id = key;
  int found = 0;
  pthread_mutex_lock(&g_fz_mu);
  for (int i = 0; i < FUSION_CACHE_SLOTS; i++) {
    const fz_entry *e = &g_fz[i];
    if (!e->layer[0] || strcmp(e->layer, layer_id) != 0) continue;
    if (features) *features = e->ngroups;
    if (rows) *rows = e->nrows;
    if (fused_groups) *fused_groups = e->fused_groups;
    if (age_s) *age_s = (long long)(time(NULL) - e->built);
    found = 1;
    break;
  }
  pthread_mutex_unlock(&g_fz_mu);
  return found;
}

/* COUNT(*) and MAX(rowid) of `where` in one pass; 0 on success. */
static int count_max_where(db_handle *db, const char *where,
                           long long *count, long long *maxrow) {
  char *q = sqlite3_mprintf("SELECT COUNT(*), COALESCE(MAX(rowid),0) "
                            "FROM intel_items WHERE %s", where);
  if (!q) return -1;
  sqlite3_stmt *s = NULL;
  int rc = -1;
  if (sqlite3_prepare_v2(db->h, q, -1, &s, NULL) == SQLITE_OK &&
      sqlite3_step(s) == SQLITE_ROW) {
    *count = sqlite3_column_int64(s, 0);
    *maxrow = sqlite3_column_int64(s, 1);
    rc = 0;
  }
  sqlite3_finalize(s);
  sqlite3_free(q);
  return rc;
}

/* Source-id interning for the grouper (open addressing, grows). */
typedef struct { char **ids; int n; int *slot; int cap; } src_tab;
static unsigned long fnv(const char *s) {
  unsigned long h = 1469598103934665603UL;
  for (; *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211UL; }
  return h;
}
static int src_intern(src_tab *t, const char *id) {
  if (!id) id = "";
  if (t->n * 2 >= t->cap) {
    int nc = t->cap ? t->cap * 2 : 256;
    int *ns = malloc((size_t)nc * sizeof *ns);
    if (!ns) return -1;
    for (int i = 0; i < nc; i++) ns[i] = -1;
    for (int i = 0; i < t->n; i++) {
      unsigned long h = fnv(t->ids[i]) & (unsigned long)(nc - 1);
      while (ns[h] >= 0) h = (h + 1) & (unsigned long)(nc - 1);
      ns[h] = i;
    }
    free(t->slot); t->slot = ns; t->cap = nc;
  }
  unsigned long h = fnv(id) & (unsigned long)(t->cap - 1);
  while (t->slot[h] >= 0) {
    if (!strcmp(t->ids[t->slot[h]], id)) return t->slot[h];
    h = (h + 1) & (unsigned long)(t->cap - 1);
  }
  char **ni = realloc(t->ids, (size_t)(t->n + 1) * sizeof *ni);
  if (!ni) return -1;
  t->ids = ni;
  t->ids[t->n] = strdup(id);
  if (!t->ids[t->n]) return -1;
  t->slot[h] = t->n;
  return t->n++;
}
static void src_tab_free(src_tab *t) {
  for (int i = 0; i < t->n; i++) free(t->ids[i]);
  free(t->ids); free(t->slot);
}

static long long now_ms(void) { return jo_mono_ms(); }   /* durations only */

/* Build the grouping of `where` into `e` (fields other than layer/count/maxrow
 * filled here). 0 on success. */
static int fz_build(db_handle *db, const fusion_rule *rule, const char *where,
                    fz_entry *e) {
  long long t0 = now_ms();
  char *q = sqlite3_mprintf(
    "SELECT rowid, source_id, lat, lon, title, properties, published_at, "
    "       fetched_at FROM intel_items WHERE %s ORDER BY rowid", where);
  if (!q) return -1;
  sqlite3_stmt *s = NULL;
  if (sqlite3_prepare_v2(db->h, q, -1, &s, NULL) != SQLITE_OK) {
    sqlite3_free(q); return -1;
  }
  sqlite3_free(q);
  fusion_row *rows = NULL;
  int n = 0, cap = 0, rc = -1;
  src_tab st = {0};
  while (sqlite3_step(s) == SQLITE_ROW) {
    if (n == cap) {
      int nc = cap ? cap * 2 : 4096;
      fusion_row *nr = realloc(rows, (size_t)nc * sizeof *nr);
      if (!nr) goto done;
      rows = nr; cap = nc;
    }
    const char *sid = (const char *)sqlite3_column_text(s, 1);
    int src = src_intern(&st, sid);
    if (src < 0) goto done;
    const char *pj = (const char *)sqlite3_column_text(s, 5);
    cJSON *props = (pj && *pj) ? cJSON_Parse(pj) : NULL;
    int has = sqlite3_column_type(s, 2) != SQLITE_NULL &&
              sqlite3_column_type(s, 3) != SQLITE_NULL;
    fusion_row_fill(&rows[n], rule, src, sid, props, pj,
                    (const char *)sqlite3_column_text(s, 4),
                    (const char *)sqlite3_column_text(s, 6),
                    (const char *)sqlite3_column_text(s, 7),
                    sqlite3_column_double(s, 2), sqlite3_column_double(s, 3),
                    has);
    rows[n].rowid = sqlite3_column_int64(s, 0);
    cJSON_Delete(props);
    n++;
  }
  {
    int *gof = malloc((size_t)(n ? n : 1) * sizeof *gof);
    unsigned char *bof = malloc((size_t)(n ? n : 1));
    int ng = gof && bof ? fusion_group(rule, rows, n, gof, bof) : -1;
    if (ng < 0) { free(gof); free(bof); goto done; }
    /* counting sort of rows by group, groups in first-row order */
    int *gidx = malloc((size_t)(n ? n : 1) * sizeof *gidx);   /* row → group no */
    int *gsize = calloc((size_t)ng + 1, sizeof *gsize);
    e->rowids = malloc((size_t)(n ? n : 1) * sizeof *e->rowids);
    e->gstart = malloc(((size_t)ng + 1) * sizeof *e->gstart);
    e->gbasis = malloc((size_t)(ng ? ng : 1));
    if (!gidx || !gsize || !e->rowids || !e->gstart || !e->gbasis) {
      free(gof); free(bof); free(gidx); free(gsize); goto done;
    }
    int g = 0;
    for (int i = 0; i < n; i++) {
      if (gof[i] == i) { gidx[i] = g; e->gbasis[g] = bof[i]; g++; }
      else gidx[i] = gidx[gof[i]];          /* gof[i] < i: already numbered */
      gsize[gidx[i]]++;
    }
    e->gstart[0] = 0;
    for (int k = 0; k < ng; k++) e->gstart[k + 1] = e->gstart[k] + gsize[k];
    for (int k = 0; k < ng; k++) gsize[k] = e->gstart[k];        /* cursors */
    for (int i = 0; i < n; i++) e->rowids[gsize[gidx[i]]++] = rows[i].rowid;
    e->ngroups = ng; e->nrows = n; e->fused_groups = 0;
    memset(e->basis_n, 0, sizeof e->basis_n);
    for (int k = 0; k < ng; k++) {
      if (e->gstart[k + 1] - e->gstart[k] < 2) continue;
      e->fused_groups++;
      if (e->gbasis[k] & FUSION_BASIS_ID)   e->basis_n[0]++;
      if (e->gbasis[k] & FUSION_BASIS_URL)  e->basis_n[1]++;
      if (e->gbasis[k] & FUSION_BASIS_PROX) e->basis_n[2]++;
    }
    free(gof); free(bof); free(gidx); free(gsize);
    rc = 0;
  }
done:
  sqlite3_finalize(s);
  for (int i = 0; i < n; i++) fusion_row_clear(&rows[i]);
  free(rows);
  src_tab_free(&st);
  e->build_ms = now_ms() - t0;
  e->built = time(NULL);
  return rc;
}

/* A page of the fusion view: copies the slice under the lock, so a rebuild
 * by another thread cannot free what this one is reading. */
typedef struct {
  int ngroups_total, nrows_total, fused_groups, basis_n[3];
  long long build_ms; time_t built; int cache_hit;
  int stale, tail_rows;        /* served from a grouping older than the rows */
  int ng;                      /* groups in this page            */
  int *gstart;                 /* ng + 1                         */
  long long *rowids;           /* gstart[ng]                     */
  unsigned char *gbasis;       /* ng                             */
} fz_page;

/* Rows of `where` stored after the grouping was built (rowid > maxrow), in
 * rowid order: served as features of their own after the grouped ones while
 * the grouping is stale (see fz_get_page). malloc'd; *n gets the count. */
static long long *fz_tail_rows(db_handle *db, const char *where,
                               long long after, int *n) {
  *n = 0;
  char *q = sqlite3_mprintf("SELECT rowid FROM intel_items WHERE (%s) AND "
                            "rowid > %lld ORDER BY rowid", where, after);
  if (!q) return NULL;
  sqlite3_stmt *s = NULL;
  long long *v = NULL; int cap = 0;
  if (sqlite3_prepare_v2(db->h, q, -1, &s, NULL) == SQLITE_OK)
    while (sqlite3_step(s) == SQLITE_ROW) {
      if (*n == cap) {
        int nc = cap ? cap * 2 : 256;
        long long *nv = realloc(v, (size_t)nc * sizeof *nv);
        if (!nv) break;
        v = nv; cap = nc;
      }
      v[(*n)++] = sqlite3_column_int64(s, 0);
    }
  sqlite3_finalize(s);
  sqlite3_free(q);
  return v;
}

/* The cached grouping for a layer, rebuilt when the predicate's COUNT or
 * MAX(rowid) moved or JO_FUSION_TTL_SEC passed — except within
 * JO_FUSION_GRACE_SEC (default 60 s) of the build, where a changed layer is
 * served from the existing grouping PLUS the rows stored since, each as a
 * feature of its own, and _meta.fusion says so (stale, rows_since_build).
 * That keeps a live layer (unified-flights receives rows continuously and
 * measured 1.8 s per rebuild over 486k rows) from paying the rebuild on every
 * request, without leaving a stored row unserved.
 *
 * A page holds at most `lim` groups AND at most `lim` rows (at least one
 * group): a moving entity's history makes a group of hundreds of rows, and a
 * page of 10,000 such groups would be the whole layer in one response. */
static int fz_get_page(db_handle *db, const fusion_rule *rule,
                       const char *layer_id, const char *where,
                       long long count, long long maxrow,
                       int off, int lim, fz_page *pg) {
  memset(pg, 0, sizeof *pg);
  int ttl = jo_env_int("JO_FUSION_TTL_SEC", 300, 0, 86400);
  int grace = jo_env_int("JO_FUSION_GRACE_SEC", 60, 0, 86400);
  time_t now = time(NULL);
  int stale = 0;
  long long built_maxrow = 0;
  pthread_mutex_lock(&g_fz_mu);
  fz_entry *hit = NULL;
  for (int i = 0; i < FUSION_CACHE_SLOTS; i++) {
    fz_entry *e = &g_fz[i];
    if (!e->layer[0] || strcmp(e->layer, layer_id)) continue;
    if (e->count == count && e->maxrow == maxrow && now - e->built <= ttl) {
      hit = e;
    } else if (grace > 0 && now - e->built <= grace && maxrow >= e->maxrow) {
      hit = e; stale = 1; built_maxrow = e->maxrow;
    }
    break;
  }
  pthread_mutex_unlock(&g_fz_mu);

  fz_entry fresh;
  if (!hit) {
    memset(&fresh, 0, sizeof fresh);
    if (fz_build(db, rule, where, &fresh) != 0) { fz_free(&fresh); return -1; }
    snprintf(fresh.layer, sizeof fresh.layer, "%s", layer_id);
    fresh.count = count; fresh.maxrow = maxrow;
  }
  int ntail = 0;
  long long *tail = stale ? fz_tail_rows(db, where, built_maxrow, &ntail) : NULL;

  pthread_mutex_lock(&g_fz_mu);
  if (!hit) {
    /* install: same layer's slot, else an empty one, else the oldest */
    int slot = -1;
    for (int i = 0; i < FUSION_CACHE_SLOTS; i++)
      if (g_fz[i].layer[0] && !strcmp(g_fz[i].layer, layer_id)) { slot = i; break; }
    for (int i = 0; slot < 0 && i < FUSION_CACHE_SLOTS; i++)
      if (!g_fz[i].layer[0]) slot = i;
    if (slot < 0) {
      slot = 0;
      for (int i = 1; i < FUSION_CACHE_SLOTS; i++)
        if (g_fz[i].built < g_fz[slot].built) slot = i;
    }
    fz_free(&g_fz[slot]);
    g_fz[slot] = fresh;
    hit = &g_fz[slot];
  } else {
    pg->cache_hit = 1;
  }
  /* re-validate: another thread may have replaced the entry meanwhile */
  if (strcmp(hit->layer, layer_id) || (stale && hit->maxrow != built_maxrow)) {
    pthread_mutex_unlock(&g_fz_mu); free(tail); return -1;
  }
  pg->stale = stale; pg->tail_rows = ntail;
  pg->ngroups_total = hit->ngroups + ntail; pg->nrows_total = hit->nrows + ntail;
  pg->fused_groups = hit->fused_groups;
  memcpy(pg->basis_n, hit->basis_n, sizeof pg->basis_n);
  pg->build_ms = hit->build_ms; pg->built = hit->built;
  int G = hit->ngroups;
  int a = off < pg->ngroups_total ? off : pg->ngroups_total;
  int b = a, rows = 0;
  while (b < pg->ngroups_total && b - a < lim) {
    int sz = b < G ? hit->gstart[b + 1] - hit->gstart[b] : 1;
    if (b > a && rows + sz > lim) break;
    rows += sz; b++;
  }
  pg->ng = b - a;
  pg->gstart = malloc(((size_t)pg->ng + 1) * sizeof *pg->gstart);
  pg->rowids = malloc((size_t)(rows ? rows : 1) * sizeof *pg->rowids);
  pg->gbasis = malloc((size_t)(pg->ng ? pg->ng : 1));
  int ok = pg->gstart && pg->rowids && pg->gbasis;
  if (ok) {
    int w = 0;
    for (int k = 0; k < pg->ng; k++) {
      int g = a + k;
      pg->gstart[k] = w;
      if (g < G) {
        for (int i = hit->gstart[g]; i < hit->gstart[g + 1]; i++)
          pg->rowids[w++] = hit->rowids[i];
        pg->gbasis[k] = hit->gbasis[g];
      } else {
        pg->rowids[w++] = tail[g - G];
        pg->gbasis[k] = 0;
      }
    }
    pg->gstart[pg->ng] = w;
  }
  pthread_mutex_unlock(&g_fz_mu);
  free(tail);
  if (!ok) { free(pg->gstart); free(pg->rowids); free(pg->gbasis); return -1; }
  return 0;
}

typedef struct { long long rowid; cJSON *f; } rid_feat;
static int rid_cmp(const void *x, const void *y) {
  long long a = ((const rid_feat *)x)->rowid, b = ((const rid_feat *)y)->rowid;
  return a < b ? -1 : a > b;
}

/* The page's features: rows fetched by rowid (chunks of 500), then each group
 * merged. Rows deleted since the grouping was built are simply absent. */
static cJSON *fz_page_features(db_handle *db, const fusion_rule *rule,
                               const fz_page *pg, int *rows_served) {
  int nr = pg->gstart[pg->ng];
  rid_feat *rf = calloc((size_t)(nr ? nr : 1), sizeof *rf);
  if (!rf) return NULL;
  int got = 0;
  for (int c = 0; c < nr; c += 500) {
    int e = c + 500 < nr ? c + 500 : nr;
    size_t cap = (size_t)(e - c) * 22 + 512;
    char *in = malloc(cap);
    if (!in) break;
    size_t len = 0;
    for (int i = c; i < e; i++)
      len += (size_t)snprintf(in + len, cap - len, "%s%lld", i > c ? "," : "",
                              pg->rowids[i]);
    char *q = sqlite3_mprintf(
      "SELECT uid, source_id, sub_source_id, record_type, lat, lon, geometry,"
      "       title, summary, link, language, published_at, fetched_at,"
      "       properties, tags, rowid"
      "  FROM intel_items WHERE rowid IN (%s)", in);
    free(in);
    if (!q) break;
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(db->h, q, -1, &s, NULL) == SQLITE_OK)
      while (sqlite3_step(s) == SQLITE_ROW && got < nr) {
        rf[got].rowid = sqlite3_column_int64(s, 15);
        rf[got].f = row_to_feature(s);
        got++;
      }
    sqlite3_finalize(s);
    sqlite3_free(q);
  }
  qsort(rf, (size_t)got, sizeof *rf, rid_cmp);

  cJSON *feats = cJSON_CreateArray();
  cJSON **mem = malloc((size_t)(nr ? nr : 1) * sizeof *mem);
  int served = 0;
  for (int g = 0; mem && g < pg->ng; g++) {
    int m = 0;
    for (int i = pg->gstart[g]; i < pg->gstart[g + 1]; i++) {
      rid_feat key = { pg->rowids[i], NULL };
      rid_feat *hitp = bsearch(&key, rf, (size_t)got, sizeof *rf, rid_cmp);
      if (hitp && hitp->f) mem[m++] = hitp->f;
    }
    if (m == 0) continue;
    served += m;
    if (m == 1) {
      /* a lone record is served exactly as stored: move it, do not copy */
      for (int i = 0; i < got; i++) if (rf[i].f == mem[0]) { rf[i].f = NULL; break; }
      cJSON_AddItemToArray(feats, mem[0]);
    } else {
      cJSON *merged = fusion_merge(rule, mem, m, pg->gbasis[g]);
      if (merged) cJSON_AddItemToArray(feats, merged);
    }
  }
  free(mem);
  for (int i = 0; i < got; i++) cJSON_Delete(rf[i].f);
  free(rf);
  if (rows_served) *rows_served = served;
  return feats;
}

char *dataapi_layer_fc(db_handle *db, const char *layer_id,
                       const char *tenant, int limit, int offset) {
  return dataapi_layer_fc_ex(db, layer_id, tenant, limit, offset, 1);
}

char *dataapi_layer_fc_ex(db_handle *db, const char *layer_id,
                          const char *tenant, int limit, int offset, int fuse) {
  return dataapi_layer_fc_win(db, layer_id, tenant, limit, offset, fuse, -1);
}

char *dataapi_layer_fc_win(db_handle *db, const char *layer_id,
                           const char *tenant, int limit, int offset, int fuse,
                           long window_sec) {
  if (!db || !layer_id || !*layer_id) return NULL;

  int member_count = 0, is_generated = 0;
  char *where = layer_where(db, layer_id, tenant, &member_count, &is_generated);
  if (!where) return NULL;                                /* unknown → 404 */

  /* THE TIME WINDOW (layers.def LAYER_WINDOW, or ?window=<seconds>). The
   * window narrows the predicate before anything is counted or paged, so
   * records_available / truncated / next_offset describe the WINDOWED set,
   * and the records the window leaves out are counted separately and stated
   * in _meta.window (rule 2: bounded in-band). The basis is the record's own
   * published_at (GDELT's DATEADDED), else when it carries none the time it
   * was fetched. ISO-8601 UTC strings compare in time order. */
  int declared_window = window_sec < 0;
  long win = declared_window ? layertab_window_sec(layer_id) : window_sec;
  char win_from[40] = "";
  long long win_outside = -1, win_total = -1;
  if (win > 0) {
    jo_iso_epoch_s((long long)time(NULL) - win, win_from, sizeof win_from);
    win_total = count_where(db, where);
    char *w2 = sqlite3_mprintf("(%s) AND COALESCE(NULLIF(published_at,''), fetched_at) >= %Q",
                               where, win_from);
    if (!w2) { free(where); return NULL; }
    char *w3 = strdup(w2);
    sqlite3_free(w2);
    if (!w3) { free(where); return NULL; }
    free(where);
    where = w3;
  }

  int lim = limit > 0 ? limit : LAYER_FC_DEFAULT_LIMIT;
  if (lim > LAYER_FC_MAX_LIMIT) lim = LAYER_FC_MAX_LIMIT;
  int off = offset > 0 ? offset : 0;

  /* The fusion grouping is cached per (layer, tenant) over its WHOLE
   * predicate; a windowed request is served unfused (stated in _meta.fusion
   * below). A key that does not fit is served unfused rather than shared. */
  char fzk[sizeof ((fz_entry *)0)->layer];
  const fusion_rule *rule =
    (fuse && fusion_enabled() && !is_generated && win <= 0 &&
     fz_key(layer_id, tenant, fzk, sizeof fzk)) ? fusion_rule_for_layer(layer_id) : NULL;
  long long available = -1, raw_count = -1, maxrow = 0;
  cJSON *feats = NULL;
  fz_page pg; memset(&pg, 0, sizeof pg);
  int fused = 0, rows_served = 0;
  long long page_ms = 0;
  if (rule && count_max_where(db, where, &raw_count, &maxrow) == 0) {
    long long t0 = now_ms();
    if (fz_get_page(db, rule, fzk, where, raw_count, maxrow, off, lim,
                    &pg) == 0) {
      feats = fz_page_features(db, rule, &pg, &rows_served);
      if (feats) { fused = 1; available = pg.ngroups_total; }
    }
    page_ms = now_ms() - t0;
  }
  if (!fused) {                     /* not an entity layer, or fusion failed */
    if (feats) cJSON_Delete(feats);
    available = raw_count >= 0 ? raw_count : count_where(db, where);
    feats = fc_features_where(db, where, lim, off);
  }
  free(where);
  if (!feats) {
    free(pg.gstart); free(pg.rowids); free(pg.gbasis);
    return NULL;
  }
  int used = cJSON_GetArraySize(feats);
  /* In the fused view the cursor counts GROUPS consumed (a group whose rows
   * were all deleted since the build yields no feature but is consumed). */
  int consumed = fused ? pg.ng : used;

  cJSON *fc = cJSON_CreateObject();
  cJSON_AddStringToObject(fc, "type", "FeatureCollection");
  cJSON_AddItemToObject(fc, "features", feats);

  const layer_row *row = layertab_get(layer_id);
  cJSON *m = cJSON_AddObjectToObject(fc, "_meta");
  cJSON_AddStringToObject(m, "layer", layer_id);
  cJSON_AddStringToObject(m, "kind",
    row ? "curated" : (is_generated ? "generated" : "declared"));
  cJSON_AddItemToObject(m, "data_type",
    (row && row->data_type) ? cJSON_CreateString(row->data_type)
                            : cJSON_CreateNull());
  cJSON_AddItemToObject(m, "modality",
    (row && row->modality) ? cJSON_CreateString(row->modality)
                           : cJSON_CreateNull());
  cJSON_AddNumberToObject(m, "member_count", member_count);
  char ts[40]; jo_iso_now(ts, sizeof ts);
  cJSON_AddStringToObject(m, "fetchedAt", ts);
  /* Rule 2, in-band: the bound and how much lies beyond it. `truncated` is
   * false only when this page really is the whole predicate. */
  if (available < 0) cJSON_AddNullToObject(m, "records_available");
  else cJSON_AddNumberToObject(m, "records_available", (double)available);
  cJSON_AddNumberToObject(m, "records_used", used);
  cJSON_AddNumberToObject(m, "limit", lim);
  cJSON_AddNumberToObject(m, "offset", off);
  int truncated = available >= 0 && (long long)off + consumed < available;
  cJSON_AddBoolToObject(m, "truncated", truncated);
  if (truncated)
    cJSON_AddNumberToObject(m, "next_offset", (double)(off + consumed));
  if (win > 0) {
    if (available >= 0 && win_total >= 0 && !fused) win_outside = win_total - available;
    cJSON *w = cJSON_AddObjectToObject(m, "window");
    cJSON_AddNumberToObject(w, "seconds", (double)win);
    cJSON_AddStringToObject(w, "from", win_from);
    cJSON_AddStringToObject(w, "basis", "published_at, else fetched_at");
    cJSON_AddBoolToObject(w, "declared", declared_window);
    if (win_total < 0) cJSON_AddNullToObject(w, "records_total");
    else cJSON_AddNumberToObject(w, "records_total", (double)win_total);
    if (win_outside < 0) cJSON_AddNullToObject(w, "records_outside");
    else cJSON_AddNumberToObject(w, "records_outside", (double)win_outside);
    cJSON_AddStringToObject(w, "all", "?window=0 serves every stored record");
  }
  cJSON_AddStringToObject(m, "served_from", "intel_items");
  if (rule) {
    /* Fusion is stated, never silent: what was folded, on which keys. The
     * counts above are FEATURES (entities); records_raw is stored rows. */
    cJSON *fz = cJSON_AddObjectToObject(m, "fusion");
    cJSON_AddBoolToObject(fz, "applied", fused);
    cJSON_AddStringToObject(fz, "rule", rule->data_type);
    cJSON_AddStringToObject(fz, "motion", rule->motion);
    if (fused) {
      cJSON_AddNumberToObject(m, "records_raw", (double)raw_count);
      cJSON_AddNumberToObject(fz, "rows", pg.nrows_total);
      cJSON_AddNumberToObject(fz, "features", pg.ngroups_total);
      cJSON_AddNumberToObject(fz, "fused_features", pg.fused_groups);
      cJSON_AddNumberToObject(fz, "rows_folded",
                              pg.nrows_total - pg.ngroups_total);
      cJSON *bc = cJSON_AddObjectToObject(fz, "basis");
      cJSON_AddNumberToObject(bc, "id", pg.basis_n[0]);
      cJSON_AddNumberToObject(bc, "url", pg.basis_n[1]);
      cJSON_AddNumberToObject(bc, "proximity+name", pg.basis_n[2]);
      cJSON_AddNumberToObject(fz, "proximity_m", rule->prox_m);
      cJSON_AddNumberToObject(fz, "page_rows", rows_served);
      cJSON_AddStringToObject(fz, "cache", pg.cache_hit ? "hit" : "built");
      cJSON_AddBoolToObject(fz, "stale", pg.stale);
      if (pg.stale) {
        cJSON_AddNumberToObject(fz, "rows_since_build", pg.tail_rows);
        cJSON_AddStringToObject(fz, "stale_note",
          "rows stored since the grouping was built are served one by one "
          "after the grouped features, unfused until the next build");
      }
      cJSON_AddNumberToObject(fz, "build_ms", (double)pg.build_ms);
      cJSON_AddNumberToObject(fz, "page_ms", (double)page_ms);
      char bt[40]; jo_iso_epoch_s(pg.built, bt, sizeof bt);
      cJSON_AddStringToObject(fz, "built_at", bt);
    } else {
      cJSON_AddStringToObject(fz, "note",
        "fusion could not be computed for this request; stored rows are "
        "served one by one");
    }
  } else if (win > 0 && fuse && fusion_rule_for_layer(layer_id)) {
    cJSON *fz = cJSON_AddObjectToObject(m, "fusion");
    cJSON_AddBoolToObject(fz, "applied", 0);
    cJSON_AddStringToObject(fz, "note", "a time-windowed view is served unfused");
  } else if (!fuse && fusion_rule_for_layer(layer_id)) {
    cJSON *fz = cJSON_AddObjectToObject(m, "fusion");
    cJSON_AddBoolToObject(fz, "applied", 0);
    cJSON_AddStringToObject(fz, "note", "raw view requested (fuse=0)");
  }
  free(pg.gstart); free(pg.rowids); free(pg.gbasis);

  char *js = cJSON_PrintUnformatted(fc);
  cJSON_Delete(fc);
  return js;
}

/* Does intel_items have ANY row for this source_id? (Used to decide the
 * graceful-empty-FC vs genuine-NULL fall-through for an unregistered id —
 * mirrors data.js serving intel rows that arrived via another path.) */
static int intel_has_source(db_handle *db, const char *source_id,
                            const char *tenant) {
  sqlite3_stmt *s = NULL;
  int has = 0;
  if (sqlite3_prepare_v2(db->h,
        "SELECT 1 FROM intel_items WHERE source_id=?1 AND "
        INTEL_ATTR_VISIBLE("intel_items.tenant_id", "intel_items.uid", "?2")
        " LIMIT 1",
        -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, source_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, tenant_or_shared(tenant), -1, SQLITE_TRANSIENT);
    has = (sqlite3_step(s) == SQLITE_ROW);
  }
  sqlite3_finalize(s);
  return has;
}

/* sources.status for the no-collector envelope's _meta.status (getSourceById
 * → source?.status ?? 'unknown'). Returns malloc'd string or NULL. */
static char *source_status(db_handle *db, const char *id) {
  sqlite3_stmt *s = NULL;
  char *st = NULL;
  if (sqlite3_prepare_v2(db->h,
        "SELECT status FROM sources WHERE id=?1", -1, &s, NULL)
      == SQLITE_OK) {
    sqlite3_bind_text(s, 1, id, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) {
      const char *v = (const char *)sqlite3_column_text(s, 0);
      if (v) st = strdup(v);
    }
  }
  sqlite3_finalize(s);
  return st;
}

/* Standard _meta block (normaliseFc/buildFcFromIntel key set + order). */
static void add_meta(cJSON *fc, const char *source, int record_count,
                     int live, const char *description,
                     const char *cache_status, long long age_ms,
                     long long ttl_ms /* <0 → omit */,
                     const char *served_from /* NULL → omit */) {
  cJSON *m = cJSON_AddObjectToObject(fc, "_meta");
  if (source) cJSON_AddStringToObject(m, "source", source);
  else        cJSON_AddNullToObject(m, "source");
  char ts[40]; jo_iso_now(ts, sizeof ts);
  cJSON_AddStringToObject(m, "fetchedAt", ts);
  cJSON_AddNumberToObject(m, "recordCount", record_count);
  cJSON_AddBoolToObject(m, "live", live ? 1 : 0);
  if (description) cJSON_AddStringToObject(m, "description", description);
  else             cJSON_AddNullToObject(m, "description");
  if (cache_status) cJSON_AddStringToObject(m, "cache_status", cache_status);
  cJSON_AddNumberToObject(m, "age_ms", (double)age_ms);
  if (ttl_ms >= 0) cJSON_AddNumberToObject(m, "ttl_ms", (double)ttl_ms);
  if (served_from) cJSON_AddStringToObject(m, "served_from", served_from);
}

/* A collector run that FAILED must not be reported in the same shape as a run
 * that succeeded and found nothing. `live:false` cannot carry the difference —
 * an empty successful run is live:false too — and `recordCount:0` with a null
 * description reads as "this layer has no data", which is a claim we did not
 * earn. Stamp the failure into _meta so the client can tell the two apart.
 * `collector_rc` is def->run()'s own return value, kept verbatim. */
static void meta_mark_run_failed(cJSON *m, int rc) {
  if (!m || rc >= 0) return;
  cJSON_AddStringToObject(m, "collector_status", "error");
  cJSON_AddNumberToObject(m, "collector_rc", rc);
  cJSON_AddBoolToObject(m, "complete", 0);
}
static const char *run_failed_note(int rc) {
  return rc < 0 ? "collector run failed; an empty result here is a FAILURE, "
                  "not a statement that this source has no data"
                : NULL;
}

/* Build the FeatureCollection from the intel_items reconstruction. Returns
 * malloc'd JSON, or NULL if there are zero geocoded rows (== buildFcFromIntel
 * returning null so the caller can fall back). `collector_rc` is <0 only when
 * this call is standing in for a run that failed: the stored rows are still
 * served (they are real), but the envelope says the refresh did not happen, so
 * they must not be read as current. */
static char *fc_from_intel(db_handle *db, const char *source_id,
                           const char *tenant,
                           const char *cache_status, long long age_ms,
                           long long ttl_ms, int *count_out, int collector_rc) {
  cJSON *feats = intel_fc_features(db, source_id, tenant);
  int n = cJSON_GetArraySize(feats);
  if (n == 0) { cJSON_Delete(feats); return NULL; }
  cJSON *fc = cJSON_CreateObject();
  cJSON_AddStringToObject(fc, "type", "FeatureCollection");
  cJSON_AddItemToObject(fc, "features", feats);
  /* buildFcFromIntel: live = (at == null) → always true on the live path.
   * Not live when the run that was supposed to refresh these rows failed. */
  add_meta(fc, source_id, n, collector_rc >= 0, run_failed_note(collector_rc),
           cache_status, age_ms, ttl_ms, "intel_items");
  meta_mark_run_failed(cJSON_GetObjectItem(fc, "_meta"), collector_rc);
  if (count_out) *count_out = n;
  char *js = cJSON_PrintUnformatted(fc);
  cJSON_Delete(fc);
  return js;
}

char *dataapi_layer(db_handle *db, const char *id, const char *tenant) {
  return dataapi_layer_admit(db, id, tenant, NULL, NULL, NULL);
}

char *dataapi_layer_admit(db_handle *db, const char *id, const char *tenant,
                          int (*allow_run)(void *), void *arg, int *refused) {
  if (refused) *refused = 0;
  if (!db || !id || !*id) return NULL;

  /* In the unified ABI collectorKey == sourceId == the registry id (data.js
   * passed all three; they coincide here). */
  const source_def *def = registry_get(id);

  /* ── No collector registered ───────────────────────────────────────────
   * data.js: serve intel_items rows that landed via another path; else the
   * explicit "No collector registered" empty FC (NOT a 404). We additionally
   * return NULL (→ caller falls through to 501) only when the id is genuinely
   * unknown AND has no rows — that's the dataapi.h contract and the closest
   * faithful analog given the C caller already tried sweepapi. */
  if (!def || !def->run) {
    /* v2: an id that is not a registered source may be a LAYER (curated in
     * core/layers.def, declared by its member sources, or a generated
     * catch-all). Serve the fused, bounded FeatureCollection — this is what
     * makes /api/data/<layerId> real for multi-source layers that previously
     * fell through to the empty-FC path. A NULL here means the id names no
     * layer either, and the source-shaped fallbacks below still apply. */
    {
      char *lfc = dataapi_layer_fc(db, id, tenant, 0, 0);
      if (lfc) return lfc;
    }
    long long ttl = get_ttl_ms(db, id);
    int n = 0;
    char *fc = fc_from_intel(db, id, tenant, "miss", 0, ttl, &n, 0);
    if (fc) return fc;
    if (!intel_has_source(db, id, tenant)) return NULL;   /* genuinely unknown */
    /* Known source id but zero geocoded rows → explicit empty FC. */
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "type", "FeatureCollection");
    cJSON_AddArrayToObject(o, "features");
    cJSON *m = cJSON_AddObjectToObject(o, "_meta");
    cJSON_AddStringToObject(m, "source", id);
    char ts[40]; jo_iso_now(ts, sizeof ts);
    cJSON_AddStringToObject(m, "fetchedAt", ts);
    cJSON_AddNumberToObject(m, "recordCount", 0);
    cJSON_AddBoolToObject(m, "live", 0);
    cJSON_AddStringToObject(m, "description",
                            "No collector registered for this source.");
    cJSON_AddStringToObject(m, "cache_status", "miss");
    cJSON_AddNumberToObject(m, "age_ms", 0);
    char *stt = source_status(db, id);
    cJSON_AddStringToObject(m, "status", stt ? stt : "unknown");
    free(stt);
    char *js = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    return js;
  }

  long long ttl = get_ttl_ms(db, id);

  /* ── 1. Cache HIT short-circuit ────────────────────────────────────────
   * data.js: when collector_cache is fresh, skip the run and serve the
   * intel_items reconstruction (cache_status:'hit'); fall back to the raw
   * cached FC for sources not yet mirrored. */
  {
    long long age = 0;
    char *cached_raw = collcache_get(db, id, &age);
    if (cached_raw) {
      int n = 0;
      char *ifc = fc_from_intel(db, id, tenant, "hit", age, ttl, &n, 0);
      if (ifc) {
        free(cached_raw);
        lw_finished(id, n, "hit");
        return ifc;
      }
      /* Fallback: stamp the cached FC's _meta like data.js does. */
      cJSON *fc = cJSON_Parse(cached_raw);
      free(cached_raw);
      if (fc) {
        cJSON *m = cJSON_GetObjectItem(fc, "_meta");
        if (!cJSON_IsObject(m)) m = cJSON_AddObjectToObject(fc, "_meta");
        cJSON_DeleteItemFromObject(m, "cache_status");
        cJSON_AddStringToObject(m, "cache_status", "hit");
        cJSON_DeleteItemFromObject(m, "age_ms");
        cJSON_AddNumberToObject(m, "age_ms", (double)age);
        cJSON_DeleteItemFromObject(m, "ttl_ms");
        cJSON_AddNumberToObject(m, "ttl_ms", (double)ttl);
        cJSON_DeleteItemFromObject(m, "served_from");
        cJSON_AddStringToObject(m, "served_from", "collector_cache");
        cJSON *fa = cJSON_GetObjectItem(fc, "features");
        int n2 = cJSON_IsArray(fa) ? cJSON_GetArraySize(fa) : 0;
        char *js = cJSON_PrintUnformatted(fc);
        cJSON_Delete(fc);
        lw_finished(id, n2, "hit");
        return js;
      }
      /* Unparseable cache row → treat as miss, fall through to run. */
    }
  }

  /* ── 2. Cache MISS — run the collector through the capture sink ─────────
   * data.js: broadcastLayerWorkStarted → collector() → mirror → respond.
   * Capture-sink run reconstructs Features exactly like lib/unified.c.
   *
   * The admission check sits HERE, and nowhere earlier, because this is the
   * one point where a read becomes a live upstream fetch; a cache hit, a layer
   * read or an unknown id costs a query and is never refused. */
  if (allow_run && !allow_run(arg)) {
    if (refused) *refused = 1;
    return NULL;
  }
  lw_started(id);

  cJSON *cap_arr = cJSON_CreateArray();
  cap_ctx cc = { cap_arr };
  intel_sink cap = { &cc, cap_emit };
  source_ctx ctx;
  memset(&ctx, 0, sizeof ctx);
  ctx.source_id = id;
  ctx.db = db;
  /* Wire a real HTTP client so on-demand runs of HTTP-backed layers (Overpass,
   * feeds, probes) fetch live data, matching the scheduled run. http_client_new
   * may return NULL under allocation pressure; the http client and every
   * collector path is NULL-tolerant (see httpclient.c do_once guard), so a NULL
   * here degrades to empty rather than crashing.
   * llm/entity/tenant remain NULL: an on-demand read, same as a non-pivot feed
   * run. Collectors needing those degrade to rc<0 → empty (handled below) —
   * no fabricated behaviour. */
  ctx.http = http_client_new();
  int rc = def->run(&ctx, &cap);
  if (ctx.http) http_client_free(ctx.http);

  /* allSettled semantics (lib/unified.c): a rejected run contributes nothing.
   * data.js's collector throw → 500; here the unified ABI returns rc<0 and
   * the faithful, more-graceful analog is the canonical empty FC (the same
   * shape data.js's no-data path produces) rather than surfacing a 500 from
   * a read endpoint. Documented choice — but the SHAPE being the same must not
   * make the two OUTCOMES indistinguishable: the rc<0 envelope now carries
   * _meta.collector_status="error", collector_rc and complete:false, and is
   * not written to collector_cache. See meta_mark_run_failed(). */
  cJSON *feats = cJSON_CreateArray();
  int emitted = 0;
  if (rc >= 0) {
    cJSON *f;
    cJSON_ArrayForEach(f, cap_arr) {
      cJSON *g = cJSON_GetObjectItem(f, "geometry");
      cJSON *p = cJSON_GetObjectItem(f, "properties");
      if (!g || !p) continue;                      /* mergeFC guard */
      cJSON_AddItemToArray(feats, cJSON_Duplicate(f, 1));
      emitted++;
    }
  }
  cJSON_Delete(cap_arr);

  /* ── Intel branch ──────────────────────────────────────────────────────
   * data.js: a non-spatial collector (data.kind === 'intel') yields an empty
   * FC tagged migrated_to_intel. In the unified ABI a non-geo source emits
   * items with no geometry/properties pair → zero captured Features. We
   * detect "ran OK, produced rows, but none geocoded" via intel_items having
   * rows for this source while the capture yielded nothing geocodable. */
  if (rc >= 0 && emitted == 0) {
    int has_rows = intel_has_source(db, id, tenant);
    if (has_rows) {
      /* Prefer the intel_items reconstruction (some rows may be geocoded by
       * a prior/concurrent real run); else the migrated-to-intel empty FC. */
      int n = 0;
      char *ifc = fc_from_intel(db, id, tenant, "miss", 0, ttl, &n, 0);  /* rc>=0 here */
      if (ifc) { cJSON_Delete(feats); lw_finished(id, n, "miss"); return ifc; }

      cJSON *fc = cJSON_CreateObject();
      cJSON_AddStringToObject(fc, "type", "FeatureCollection");
      cJSON_AddItemToObject(fc, "features", feats);   /* empty */
      cJSON *m = cJSON_AddObjectToObject(fc, "_meta");
      cJSON_AddStringToObject(m, "source", id);
      char ts[40]; jo_iso_now(ts, sizeof ts);
      cJSON_AddStringToObject(m, "fetchedAt", ts);
      cJSON_AddNumberToObject(m, "recordCount", 0);
      cJSON_AddBoolToObject(m, "live", 0);
      cJSON_AddStringToObject(m, "description",
                              "Migrated to /api/intel/items");
      cJSON_AddBoolToObject(m, "migrated_to_intel", 1);
      char ep[320];
      snprintf(ep, sizeof ep, "/api/intel/items?source=%s", id);
      cJSON_AddStringToObject(m, "intel_endpoint", ep);
      cJSON_AddStringToObject(m, "cache_status", "miss");
      cJSON_AddNumberToObject(m, "age_ms", 0);
      char *js = cJSON_PrintUnformatted(fc);
      cJSON_Delete(fc);
      lw_finished(id, 0, "miss");
      return js;
    }
  }

  /* ── normaliseFc + cache the collector FC ──────────────────────────────
   * Assemble the canonical envelope from the captured Features, persist it
   * to collector_cache for the TTL window (data.js: setCached then prefer
   * the intel_items reconstruction, fall back to this FC). */
  {
    cJSON *fc = cJSON_CreateObject();
    cJSON_AddStringToObject(fc, "type", "FeatureCollection");
    cJSON_AddItemToObject(fc, "features", feats);    /* ownership moves */
    add_meta(fc, id, emitted, emitted > 0, run_failed_note(rc),
             NULL, -1, -1, NULL);
    meta_mark_run_failed(cJSON_GetObjectItem(fc, "_meta"), rc);
    /* Never cache a failed run. Writing the empty envelope to collector_cache
     * would turn one transient upstream failure into TTL-worth of responses
     * that additionally claim `cache_status:"hit"` — i.e. the failure would
     * stop being visible at all after the first request. */
    if (rc >= 0) {
      char *raw = cJSON_PrintUnformatted(fc);
      if (raw) { collcache_set(db, id, raw, ttl); free(raw); }
    }

    /* Prefer intel_items reconstruction (carries record_type/sub_source_id/
     * geom_source the cached FC lacks); fall back to the normalised FC. */
    int n = 0;
    char *ifc = fc_from_intel(db, id, tenant, "miss", 0, ttl, &n, rc);
    if (ifc) { cJSON_Delete(fc); lw_finished(id, n, "miss"); return ifc; }

    /* Fallback path: re-stamp _meta with cache fields + served_from. */
    cJSON *m = cJSON_GetObjectItem(fc, "_meta");
    cJSON_AddStringToObject(m, "cache_status", "miss");
    cJSON_DeleteItemFromObject(m, "age_ms");
    cJSON_AddNumberToObject(m, "age_ms", 0);
    cJSON_AddNumberToObject(m, "ttl_ms", (double)ttl);
    cJSON_AddStringToObject(m, "served_from", "collector_cache");
    char *js = cJSON_PrintUnformatted(fc);
    cJSON_Delete(fc);
    lw_finished(id, emitted, "miss");
    return js;
  }
}
