/* core/dataapi.h — generic collector data-layer endpoint.
 *
 * Port of server/src/routes/data.js (the /api/data/:id route family +
 * respondWithData). The Node route is ~50 explicit per-id router.get()
 * handlers that all funnel into one respondWithData(); under the unified C
 * ABI (source_kind deleted — every collector is a registered source_def in
 * registry.c) that collapses to a single dispatcher keyed on the source id.
 *
 * The sweep layers (unified-* / cameras / unified-stations / ...) are
 * already served by core/sweepapi.c; the caller tries that first. The
 * dataapi_layer entrypoint
 * therefore only needs the *non-sweep* registered collectors:
 *
 *   registry_get(id) → run() through an in-memory CAPTURE intel_sink
 *   (reconstruct each emitted item's Feature from geometry_geojson +
 *   properties_json, exactly like lib/unified.c's cap_emit) → assemble the
 *   canonical { type:'FeatureCollection', features, _meta:{...} } envelope
 *   respondWithData() returns, gated by the collector_cache TTL.
 *
 * Returns: a malloc'd FeatureCollection JSON string (caller frees), OR NULL
 * iff `id` is genuinely not a registered source AND has no intel_items rows —
 * i.e. dataapi cannot handle it and the caller should fall through (501).
 * A registered (or rows-bearing) id ALWAYS yields an FC, never NULL: the
 * empty-FC-when-no-collector graceful path from data.js's respondWithData is
 * preserved (no 404 for a known-but-empty source).
 */
#ifndef JO_DATAAPI_H
#define JO_DATAAPI_H
#include "db.h"

/* TENANCY: every intel_items read below is scoped to `tenant`'s own rows plus
 * the shared corpus (tenant_id 'legacy'), the predicate every other intel read
 * uses (intelapi.c, nearapi.c, exportapi.c). `tenant` NULL or "" means the
 * shared corpus ONLY, never every tenant's rows. */
char *dataapi_layer(db_handle *db, const char *id, const char *tenant);

/* dataapi_layer() with an admission check consulted ONLY when the call would
 * run the layer's collector (a registered source on a cache miss). allow_run
 * returning 0 refuses the run: NULL comes back with *refused = 1 and nothing
 * was fetched. httpd.c charges a per-user RL_COLLECTOR_RUN budget here, so a
 * signed-in user walking /api/data/<id> across thousands of cold ids cannot
 * turn into thousands of live collector runs. allow_run NULL == dataapi_layer. */
char *dataapi_layer_admit(db_handle *db, const char *id, const char *tenant,
                          int (*allow_run)(void *), void *arg, int *refused);

/* GET /api/layers/:layerId/geojson — the fused FeatureCollection of a LAYER
 * (curated in core/layers.def, declared by member sources, or a generated
 * `rt-<slug>` / `unassigned-geocoded` catch-all): every geocoded intel_items
 * row of the layer's member sources (or of the catch-all's predicate),
 * bounded by limit/offset over a total order with in-band
 * records_available / records_used / truncated / next_offset meta (house
 * rule 2 — one crime layer measured ~300 MB unbounded). limit<=0 → 10000,
 * capped at 50000; offset<=0 → 0. NULL iff `layer_id` names no layer this
 * server knows (caller → 404). A known-but-empty layer serves an honest
 * empty FC, never invented points. */
char *dataapi_layer_fc(db_handle *db, const char *layer_id,
                       const char *tenant, int limit, int offset);

/* The same, with entity fusion chosen explicitly. A layer whose data_type has
 * a row in core/fusion_keys.def is served FUSED by dataapi_layer_fc(): one
 * feature per entity, every member kept (core/entity_fusion.h), limit/offset
 * and records_available counted in FEATURES, the stored row count beside it
 * as records_raw, and the fusion's own figures in _meta.fusion. fuse=0 serves
 * the stored rows one by one (the raw view, `?fuse=0` on the route).
 * JO_FUSION=0 turns fusion off server-wide. */
char *dataapi_layer_fc_ex(db_handle *db, const char *layer_id,
                          const char *tenant, int limit, int offset, int fuse);

/* The same, with the time window chosen: window_sec < 0 = the layer's
 * declared default (layers.def LAYER_WINDOW; none = whole layer), 0 = the
 * whole layer, > 0 = records whose published_at (else fetched_at) is within
 * the last window_sec seconds. A windowed response carries _meta.window
 * {seconds, from, basis, declared, records_total, records_outside}. */
char *dataapi_layer_fc_win(db_handle *db, const char *layer_id,
                           const char *tenant, int limit, int offset, int fuse,
                           long window_sec);

/* 1 when GET /api/data/<id> must be served by the fused layer builder rather
 * than a per-source or sweep path: `id` is a curated layer with a fusion
 * rule (and fusion is on), so both clients read the same entities. */
int dataapi_layer_is_fused(const char *id);

/* What the fusion cache knows about a fused layer, WITHOUT building it: the
 * entity count of its last grouping (`features`), the stored rows that
 * grouping covered (`rows`), the groups with more than one member, and the
 * grouping's age in seconds. Returns 1 when a grouping is cached, 0 when none
 * is (the layer has not been served since start-up or its entry was evicted)
 * — then nothing is written. GET /api/layers reads this so its counts are
 * entity-aware at no cost; a count it cannot read cheaply is null there,
 * never estimated.
 *
 * The cache is keyed by (layer, tenant): a grouping is built over the
 * tenant-scoped predicate (the caller's own rows plus the shared corpus,
 * core/intel_attr.h), so one workspace's grouping is never served or counted
 * for another. `tenant` NULL/"" reads the shared-corpus grouping, the only
 * one the shared (cached) layer listing may report. */
int dataapi_fusion_cached(const char *layer_id, const char *tenant,
                          long long *features,
                          long long *rows, long long *fused_groups,
                          long long *age_s);

#endif
