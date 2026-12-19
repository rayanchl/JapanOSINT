/* core/miscapi.h — Wave-1 P7 routes that are self-contained reads off the
 * shared japanmap.db (no tenant/pipeline/collector-framework dependency).
 * Single C backend; faithful behaviour, not Node byte-parity. */
#ifndef JO_MISCAPI_H
#define JO_MISCAPI_H
#include "db.h"

/* GET /api/sources/:id — malloc'd typed row object, NULL → 404. */
char *miscapi_source_by_id(db_handle *db, const char *id);

/* PUT /api/sources/:id/schedule — body {"mode":"map_cron"|"search_only"}.
 * Returns the updated source row JSON; NULL if `id` unknown (→404); the
 * sentinel "\1bad" if the mode is invalid (caller → 400); the sentinel "\1err"
 * if the UPDATE itself failed (caller → 500). The last one exists because
 * sqlite3_changes() is per-connection and survives a failed step, so a busy
 * write used to be reported as a successful one. */
char *miscapi_set_schedule(db_handle *db, const char *id, const char *body);

/* GET /api/sources/:id/logs?limit&offset — newest first.
 * NULL when the source id is unknown (caller → 404).
 *
 * SHAPE CHANGED, deliberately. This returned a bare JSON array capped at 500
 * rows: with 800 rows stored it served 500 and the body said nothing about the
 * other 300, and a bare array has no key in which to say it. It now returns
 *
 *   {"data":[…],"page":{"limit":N,"offset":K,"total":M},
 *    "meta":{"fetched_at":"…","filters":{"source_id":"…"}}}
 *
 * — the envelope the rest of this API uses, with `total` a measured COUNT(*).
 * `offset` is new so the rows past the cap are reachable and not merely
 * counted. The reasoning, and the checks that no client or contract fixture
 * depended on the old shape, are recorded above the implementation. */
char *miscapi_source_logs(db_handle *db, const char *id, int limit, int offset);

/* GET /api/layers — the layer TAXONOMY (v2). A bare JSON array; each element
 * carries id/name/category, data_type + modality (JSON null = undeclared,
 * never inferred), kind ("curated" from core/layers.def | "declared" from a
 * source's own .layer | "generated" catch-all per record_type), its member
 * sources, a measured records_geocoded (null if the count query failed), and
 * the v1 temporal disposition. Every geocoded intel_items row is credited to
 * exactly one listed layer — the catch-all rows are what make that total.
 * `db` may be NULL (counts and generated layers are then null/absent).
 * Contract fixture: tests/contract/_api_layers_v2.json.
 *
 * TENANCY. The counts and the generated rt-* layers are the SHARED corpus
 * only: 'legacy' rows no workspace's search produced (core/intel_attr.h).
 * The listing is cached for every caller (core/httpd.c), so no workspace's
 * own rows may be in it; miscapi_layers_overlay() adds the caller's. */
char *miscapi_list_layers(db_handle *db);

/* The caller's own part over a cached shared listing `base`: rows stored
 * under `tenant`, plus shared rows a search of its own produced, credited to
 * the same layers (a generated layer they alone make is added, stamped
 * counts_as_of now). Every layer credited carries
 * `records_geocoded_workspace` (the workspace's part of records_geocoded)
 * and `workspace_counts_as_of`. Returns 0 when the workspace has no geocoded
 * row of its own (*out NULL: serve `base` as is), 1 with *out the caller's
 * listing (malloc'd; every count null if its part could not be measured),
 * -1 when `base` could not be re-serialised. `as_of` is unused, reserved. */
int miscapi_layers_overlay(db_handle *db, const char *tenant, const char *base,
                           const char *as_of, char **out);

/* GET /api/layers/:layerId/geojson is served by dataapi_layer_fc (dataapi.h):
 * the real fused FeatureCollection, bounded with in-band truncation meta. */

/* GET /api/follow/recent is served from fetch_log by core/httpd.c
 * (follow_recent_route); the old not_implemented stub here is gone. */

#endif
